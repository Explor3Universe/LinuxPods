// SPDX-License-Identifier: GPL-3.0-or-later

#include "mediacontroller.h"
#include "logger.h"
#include "eardetection.hpp"
#include "playerstatuswatcher.h"
#include "pulseaudiocontroller.h"

#include <QDebug>
#include <QProcess>
#include <QRegularExpression>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QTimer>

namespace {
// Profile names in order of preference. Plain "a2dp-sink" lets PipeWire pick
// the codec (AAC for AirPods); "a2dp_sink" is the PulseAudio name.
const QStringList kA2dpProfiles = {
    QStringLiteral("a2dp-sink"), QStringLiteral("a2dp-sink-aac"),
    QStringLiteral("a2dp-sink-sbc_xq"), QStringLiteral("a2dp-sink-sbc"),
    QStringLiteral("a2dp_sink")};

bool isA2dpProfileName(const QString &name)
{
    return name.startsWith(QLatin1String("a2dp"));
}

// Resume only if the buds go back in reasonably soon after we paused.
constexpr qint64 kResumeWindowMs = 5 * 60 * 1000;
}

MediaController::MediaController(QObject *parent) : QObject(parent) {
  m_pulseAudio = new PulseAudioController(this);
  if (!m_pulseAudio->initialize())
  {
    LOG_ERROR("Failed to initialize PulseAudio controller");
  }
}

void MediaController::handleEarDetection(EarDetection *earDetection)
{
  if (earDetectionBehavior == Disabled)
  {
    LOG_DEBUG("Ear detection is disabled, ignoring status");
    return;
  }

  bool primaryInEar = earDetection->isPrimaryInEar();
  bool secondaryInEar = earDetection->isSecondaryInEar();

  LOG_DEBUG("Ear detection status: primaryInEar="
            << primaryInEar << ", secondaryInEar=" << secondaryInEar
            << ", isAirPodsActive=" << isActiveOutputDeviceAirPods());

  // First handle playback pausing based on selected behavior
  bool shouldPause = false;
  bool shouldResume = false;

  if (earDetectionBehavior == PauseWhenOneRemoved)
  {
    shouldPause = !primaryInEar || !secondaryInEar;
    shouldResume = primaryInEar && secondaryInEar;
  }
  else if (earDetectionBehavior == PauseWhenBothRemoved)
  {
    shouldPause = !primaryInEar && !secondaryInEar;
    shouldResume = primaryInEar || secondaryInEar;
  }

  m_resumeWanted = shouldResume;

  if (shouldPause && isActiveOutputDeviceAirPods())
  {
    LOG_DEBUG("Pausing playback for ear detection");
    pause(); // only touches players that are actually playing
  }

  // Then handle device profile switching
  if (primaryInEar || secondaryInEar)
  {
    LOG_INFO("At least one AirPod is in ear");
    const bool switched = activateA2dpProfile();

    // Resume if conditions are met and we previously paused. Right after a
    // profile switch the AirPods sink needs a moment to become the default
    // output, so retry briefly.
    if (shouldResume && !pausedByAppServices.isEmpty())
      tryResume(switched ? 5 : 1);
  }
  else
  {
    LOG_INFO("Both AirPods are out of ear");
    removeAudioOutputDevice();
  }
}

void MediaController::tryResume(int attemptsLeft)
{
  if (!m_resumeWanted || pausedByAppServices.isEmpty())
    return;
  if (m_pausedAt.isValid() && m_pausedAt.elapsed() > kResumeWindowMs)
  {
    LOG_INFO("Paused too long ago, not resuming automatically");
    pausedByAppServices.clear();
    return;
  }
  if (isActiveOutputDeviceAirPods())
  {
    play();
    return;
  }
  if (attemptsLeft > 1)
  {
    QTimer::singleShot(700, this, [this, attemptsLeft]() { tryResume(attemptsLeft - 1); });
  }
}

void MediaController::handleDeviceDisconnected()
{
  // Whatever we paused belongs to the previous session.
  pausedByAppServices.clear();
  m_resumeWanted = false;
  // Conversational awareness may have lowered the volume and the link
  // dropped before the "voice ended" event: put the volume back.
  if (initialVolume != -1 && !m_caSink.isEmpty())
  {
    if (m_pulseAudio->setSinkVolume(m_caSink, m_caSavedVolume))
      LOG_INFO("Volume restored to " << initialVolume << "% after disconnect");
  }
  initialVolume = -1;
  m_caSink.clear();
}

void MediaController::setEarDetectionBehavior(EarDetectionBehavior behavior)
{
  earDetectionBehavior = behavior;
  LOG_INFO("Set ear detection behavior to: " << behavior);
}

void MediaController::followMediaChanges() {
  playerStatusWatcher = new PlayerStatusWatcher("", this);
  connect(playerStatusWatcher, &PlayerStatusWatcher::playbackStatusChanged,
          this, [this](const QString &status)
          {
            LOG_DEBUG("Playback status changed: " << status);
            MediaState state = mediaStateFromPlayerctlOutput(status);
            // Something started playing on its own (the user, or our own
            // play(), which already cleared the list): forget what we paused,
            // so a later manual pause is not undone by putting a bud back in.
            if (state == Playing && !m_resumeInProgress)
              pausedByAppServices.clear();
            emit mediaStateChanged(state);
          });
}

bool MediaController::isActiveOutputDeviceAirPods() {
  if (connectedDeviceMacAddress.isEmpty())
    return false; // contains("") would be true for any sink
  QString defaultSink = m_pulseAudio->getDefaultSink();
  LOG_DEBUG("Default sink: " << defaultSink);
  return defaultSink.contains(connectedDeviceMacAddress);
}

void MediaController::handleConversationalAwareness(const QByteArray &data) {
    if (data.size() < 10) {
        LOG_ERROR("Invalid conversational awareness packet");
        return;
    }

    uint8_t flag = (uint8_t)data[9];

    switch (flag) {
    case 0x01:
        LOG_INFO("Conversational awareness event: voice detected");

        if (initialVolume == -1 && isActiveOutputDeviceAirPods()) {
            const QString sink = m_pulseAudio->getDefaultSink();
            if (m_pulseAudio->getSinkVolume(sink, &m_caSavedVolume)) {
                m_caSink = sink;
                initialVolume = int(pa_cvolume_max(&m_caSavedVolume) * 100 / PA_VOLUME_NORM);
                LOG_DEBUG("Initial volume saved: " << initialVolume << "%");
            }
        }

        // Lower the same sink we saved, keeping the channel balance.
        if (initialVolume != -1 && !m_caSink.isEmpty()) {
            pa_cvolume lowered = m_caSavedVolume;
            pa_cvolume_scale(&lowered, pa_cvolume_max(&m_caSavedVolume) / 5);
            if (m_pulseAudio->setSinkVolume(m_caSink, lowered))
                LOG_INFO("Volume lowered to " << initialVolume / 5 << "%");
        }
        break;

    case 0x08:
        LOG_INFO("Conversational awareness disabled");
        initialVolume = -1;
        break;

    case 0x09:
        LOG_INFO("Conversational awareness enabled");
        break;

    default:
        LOG_INFO("Conversational awareness event: voice ended");

        if (initialVolume != -1 && !m_caSink.isEmpty()) {
            if (m_pulseAudio->setSinkVolume(m_caSink, m_caSavedVolume))
                LOG_INFO("Volume restored to " << initialVolume << "%");
            initialVolume = -1;
            m_caSink.clear();
        }
        break;
    }
}


bool MediaController::isA2dpProfileAvailable() {
  return !getPreferredA2dpProfile().isEmpty();
}

QString MediaController::getPreferredA2dpProfile() {
  if (m_deviceOutputName.isEmpty()) {
    return QString();
  }

  const PulseAudioController::CardProfiles card = m_pulseAudio->getCardProfiles(m_deviceOutputName);
  if (!card.found) {
    return QString();
  }
  if (!m_cachedA2dpProfile.isEmpty() && card.available.contains(m_cachedA2dpProfile)) {
    return m_cachedA2dpProfile;
  }
  for (const QString &profile : kA2dpProfiles) {
    if (card.available.contains(profile)) {
      LOG_INFO("Selected A2DP profile: " << profile);
      m_cachedA2dpProfile = profile;
      return profile;
    }
  }

  m_cachedA2dpProfile.clear();
  return QString();
}

bool MediaController::activateA2dpProfile() {
  if (connectedDeviceMacAddress.isEmpty()) {
    LOG_WARN("Connected device MAC address is empty, cannot activate A2DP profile");
    return false;
  }

  const PulseAudioController::CardProfiles card = currentCard();
  if (!card.found) {
    // Normal right after connecting: the audio card shows up a little later.
    LOG_DEBUG("No audio card for the AirPods yet, cannot activate A2DP profile");
    return false;
  }

  // Only bring the card back from "off" (set by us when both buds came out).
  // Leave A2DP alone (keeps the codec PipeWire or the user picked) and never
  // switch away from the headset profile during a call.
  if (card.active != QLatin1String("off")) {
    LOG_DEBUG("Card profile is " << card.active << ", leaving it unchanged");
    return false;
  }

  const QString preferredProfile = getPreferredA2dpProfile();
  if (preferredProfile.isEmpty()) {
    // Used to restart WirePlumber here, which cut audio on every Bluetooth
    // device and blocked the daemon. Just report it.
    LOG_WARN("No A2DP profile offered for " << m_deviceOutputName);
    return false;
  }

  LOG_INFO("Activating A2DP profile for AirPods: " << preferredProfile);
  if (!m_pulseAudio->setCardProfile(m_deviceOutputName, preferredProfile)) {
    LOG_ERROR("Failed to activate A2DP profile: " << preferredProfile);
    return false;
  }
  LOG_INFO("A2DP profile activated");
  return true;
}

void MediaController::removeAudioOutputDevice() {
  if (connectedDeviceMacAddress.isEmpty()) {
    LOG_WARN("Connected device MAC address is empty, cannot remove audio output device");
    return;
  }

  const PulseAudioController::CardProfiles card = currentCard();
  if (!card.found || !isA2dpProfileName(card.active)) {
    // Not playing music through A2DP (call in progress, already off, ...).
    LOG_DEBUG("Card profile is " << card.active << ", not switching it off");
    return;
  }
  // Only switch off what we can switch back on later.
  if (getPreferredA2dpProfile().isEmpty()) {
    LOG_WARN("No A2DP profile to restore later, keeping the card active");
    return;
  }

  LOG_INFO("Removing AirPods as audio output device");
  if (!m_pulseAudio->setCardProfile(m_deviceOutputName, "off")) {
    LOG_ERROR("Failed to remove AirPods as audio output device");
  }
}

void MediaController::setConnectedDeviceMacAddress(const QString &macAddress) {
  connectedDeviceMacAddress = macAddress;
  m_deviceOutputName = getAudioDeviceName();
  m_cachedA2dpProfile.clear();
  if (m_deviceOutputName.isEmpty())
    LOG_DEBUG("No audio card for " << macAddress << " yet");
  else
    LOG_INFO("Device output name set to: " << m_deviceOutputName);
}

// Profile info of the AirPods' audio card. The card appears a few seconds
// after the AAP link and is recreated when the audio connection drops, so
// the cached name is re-resolved whenever it no longer matches a card.
PulseAudioController::CardProfiles MediaController::currentCard() {
  PulseAudioController::CardProfiles card = m_pulseAudio->getCardProfiles(m_deviceOutputName);
  if (!card.found) {
    m_deviceOutputName = getAudioDeviceName();
    m_cachedA2dpProfile.clear();
    card = m_pulseAudio->getCardProfiles(m_deviceOutputName);
    if (card.found)
      LOG_INFO("Device output name set to: " << m_deviceOutputName);
  }
  return card;
}

MediaController::MediaState MediaController::mediaStateFromPlayerctlOutput(
    const QString &output) const {
  if (output == "Playing") {
    return MediaState::Playing;
  } else if (output == "Paused") {
    return MediaState::Paused;
  } else {
    return MediaState::Stopped;
  }
}

MediaController::MediaState MediaController::getCurrentMediaState() const
{
  return mediaStateFromPlayerctlOutput(PlayerStatusWatcher::getCurrentPlaybackStatus(""));
}

QStringList MediaController::getPlayingMediaPlayers()
{
  QStringList playing;
  for (const QString &service : PlayerStatusWatcher::mprisPlayers())
  {
    if (PlayerStatusWatcher::playbackStatus(service) == QLatin1String("Playing"))
      playing << service;
  }
  return playing;
}

void MediaController::play()
{
  if (pausedByAppServices.isEmpty())
  {
    LOG_INFO("No services to resume");
    return;
  }

  int resumedCount = 0;
  m_resumeInProgress = true;
  for (const QString &service : std::as_const(pausedByAppServices))
  {
    // Only players still paused: one the user stopped or closed, or that
    // is already playing again, is left alone.
    if (PlayerStatusWatcher::playbackStatus(service) != QLatin1String("Paused"))
    {
      LOG_DEBUG("Not resuming " << service << ": no longer paused");
      continue;
    }
    if (PlayerStatusWatcher::callPlayer(service, QStringLiteral("Play")))
    {
      LOG_INFO("Resumed playback for: " << service);
      resumedCount++;
    }
    else
    {
      LOG_ERROR("Failed to resume " << service);
    }
  }
  m_resumeInProgress = false;
  pausedByAppServices.clear();

  if (resumedCount > 0)
    LOG_INFO("Resumed " << resumedCount << " media player(s) via DBus");
}

void MediaController::pause()
{
  int pausedCount = 0;
  for (const QString &service : getPlayingMediaPlayers())
  {
    if (PlayerStatusWatcher::callPlayer(service, QStringLiteral("Pause")))
    {
      LOG_INFO("Paused playback for: " << service);
      // Keep earlier entries: removing the second bud must not forget what
      // the first one paused.
      if (!pausedByAppServices.contains(service))
        pausedByAppServices << service;
      pausedCount++;
    }
    else
    {
      LOG_ERROR("Failed to pause " << service);
    }
  }

  if (pausedCount > 0)
  {
    m_pausedAt.start();
    LOG_INFO("Paused " << pausedCount << " media player(s) via DBus");
  }
  else
  {
    LOG_DEBUG("No playing media players found to pause");
  }
}

MediaController::~MediaController() {
}

QString MediaController::getAudioDeviceName()
{
  if (connectedDeviceMacAddress.isEmpty()) { return QString(); }

  // Empty until PipeWire/PulseAudio has created the card (not an error).
  return m_pulseAudio->getCardNameForDevice(connectedDeviceMacAddress);
}