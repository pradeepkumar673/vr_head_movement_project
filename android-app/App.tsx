import React, { useEffect, useState } from 'react';
import {
  AppState,
  AppStateStatus,
  PermissionsAndroid,
  Platform,
  SafeAreaView,
  ScrollView,
  StatusBar,
  StyleSheet,
  Text,
  TextInput,
  TouchableOpacity,
  View,
} from 'react-native';
import {
  createDisconnectedStatus,
  getVrNativeModule,
  HardwareStatus,
} from './src/native/VrNativeBridge';
import { VrHeadsetView } from './src/native/VrHeadsetView';
import {
  AppSettings,
  clampRange,
  clampSensitivity,
  DEFAULT_SETTINGS,
  loadPersistedSettings,
  savePersistedSettings,
} from './src/state/settingsStore';

type ScreenTab = 'HOME' | 'SETTINGS' | 'CALIBRATION' | 'VIEWER';

function StepperRow({
  label,
  valueText,
  onMinus,
  onPlus,
}: {
  label: string;
  valueText: string;
  onMinus: () => void;
  onPlus: () => void;
}) {
  return (
    <View style={styles.stepperRow}>
      <Text style={styles.label}>
        {label}: {valueText}
      </Text>
      <View style={styles.row}>
        <TouchableOpacity style={styles.smallBtn} onPress={onMinus}>
          <Text style={styles.btnText}>-</Text>
        </TouchableOpacity>
        <TouchableOpacity style={styles.smallBtn} onPress={onPlus}>
          <Text style={styles.btnText}>+</Text>
        </TouchableOpacity>
      </View>
    </View>
  );
}

export default function App(): React.JSX.Element {
  const nativeMod = getVrNativeModule();
  const [tab, setTab] = useState<ScreenTab>('HOME');
  const [status, setStatus] = useState<HardwareStatus>(
    createDisconnectedStatus(nativeMod ? 'Not started' : 'Native Android module unavailable')
  );
  const [settings, setSettings] = useState<AppSettings>(DEFAULT_SETTINGS);
  const [permissionNote, setPermissionNote] = useState<string>('Permissions not yet checked');

  const refreshStatus = async () => {
    if (!nativeMod) {
      setStatus(createDisconnectedStatus('Native Android module unavailable'));
      return;
    }
    try {
      const s = await nativeMod.getHardwareStatus();
      setStatus(s);
    } catch (e) {
      setStatus(createDisconnectedStatus(String(e)));
    }
  };

  useEffect(() => {
    void loadPersistedSettings(nativeMod).then(async (loaded) => {
      setSettings(loaded);
      if (nativeMod) {
        await nativeMod.updateLensSettings(loaded.lens);
      }
    });
    void refreshStatus();

    const timer = setInterval(() => {
      void refreshStatus();
    }, 1500);

    const sub = AppState.addEventListener('change', (nextState: AppStateStatus) => {
      if (nextState !== 'active' && nativeMod) {
        void nativeMod.stopTracking();
        void nativeMod.stopVideoStream();
      } else if (nextState === 'active') {
        void refreshStatus();
      }
    });
    return () => {
      clearInterval(timer);
      sub.remove();
    };
  }, []);

  const requestRequiredPermissions = async () => {
    if (Platform.OS !== 'android') return;
    const res = await PermissionsAndroid.requestMultiple([
      PermissionsAndroid.PERMISSIONS.ACCESS_FINE_LOCATION,
    ]);
    const granted = Object.values(res).every((r) => r === PermissionsAndroid.RESULTS.GRANTED);
    setPermissionNote(
      granted
        ? 'Local network / Wi-Fi state permission granted.'
        : 'Permission denied. Hotspot IP auto-detection may be limited; manual PC IP still works.'
    );
  };

  const updateAndSave = async (next: AppSettings) => {
    setSettings(next);
    if (nativeMod) {
      await nativeMod.updateLensSettings(next.lens);
      await nativeMod.updateTrackingSettings(next.tracking);
    }
    await savePersistedSettings(nativeMod, next);
  };

  const handleStart = async () => {
    if (!nativeMod) return;
    await nativeMod.updateLensSettings(settings.lens);
    await nativeMod.startTracking(settings.tracking);
    await nativeMod.startVideoStream(settings.pcHostIp, settings.signalingPort, settings.pairingToken);
    await refreshStatus();
  };

  const handleUnpair = async () => {
    if (!nativeMod) return;
    await nativeMod.unpairVideoStream(settings.pcHostIp, settings.signalingPort, settings.pairingToken);
    await refreshStatus();
  };

  const handleStop = async () => {
    if (!nativeMod) return;
    await nativeMod.stopTracking();
    await nativeMod.stopVideoStream();
    await nativeMod.setImmersiveLandscape(false);
    setTab('HOME');
    await refreshStatus();
  };

  const enterHeadsetView = async () => {
    if (nativeMod) {
      await nativeMod.updateLensSettings(settings.lens);
      await nativeMod.setImmersiveLandscape(true);
    }
    setTab('VIEWER');
  };

  const exitHeadsetView = async () => {
    if (nativeMod) {
      await nativeMod.setImmersiveLandscape(false);
    }
    setTab('HOME');
  };

  if (tab === 'VIEWER') {
    return (
      <View style={styles.viewerContainer}>
        <VrHeadsetView style={StyleSheet.absoluteFill} showTestGrid={settings.lens.showTestGrid} />
        <View style={styles.viewerOverlayTop}>
          <Text style={styles.monoBadge}>
            Duplicated mono: same image to both eyes; no true stereoscopic depth.
          </Text>
          <Text style={styles.viewerSub}>
            WebRTC: {status.streamState} | Decoder ({status.decoderSource === 'WEBRTC_ACTIVE' ? 'Active' : 'Probe'}): {status.decoderName ?? 'None'} ({status.isHardwareDecoder ? 'HW' : 'SW'}) | Frames: {status.framesRendered} ({status.videoWidth}x{status.videoHeight}) | Tracking: {status.trackingActive ? status.sensorMode : 'OFF'}
          </Text>
        </View>
        <View style={styles.viewerOverlayBottom}>
          <TouchableOpacity
            style={styles.viewerBtn}
            onPress={() =>
              void updateAndSave({
                ...settings,
                lens: { ...settings.lens, ipdOffsetPx: clampRange(settings.lens.ipdOffsetPx - 8, -120, 240, 4) },
              })
            }>
            <Text style={styles.btnText}>IPD -</Text>
          </TouchableOpacity>
          <TouchableOpacity
            style={styles.viewerBtn}
            onPress={() =>
              void updateAndSave({
                ...settings,
                lens: { ...settings.lens, ipdOffsetPx: clampRange(settings.lens.ipdOffsetPx + 8, -120, 240, 4) },
              })
            }>
            <Text style={styles.btnText}>IPD + ({settings.lens.ipdOffsetPx})</Text>
          </TouchableOpacity>
          <TouchableOpacity
            style={styles.viewerBtn}
            onPress={() =>
              void updateAndSave({
                ...settings,
                lens: { ...settings.lens, scale: clampRange(settings.lens.scale - 0.1, 0.5, 2.5, 0.05) },
              })
            }>
            <Text style={styles.btnText}>Zoom -</Text>
          </TouchableOpacity>
          <TouchableOpacity
            style={styles.viewerBtn}
            onPress={() =>
              void updateAndSave({
                ...settings,
                lens: { ...settings.lens, scale: clampRange(settings.lens.scale + 0.1, 0.5, 2.5, 0.05) },
              })
            }>
            <Text style={styles.btnText}>Zoom +</Text>
          </TouchableOpacity>
          <TouchableOpacity
            style={styles.viewerBtn}
            onPress={() => void nativeMod?.recenterOrientation()}>
            <Text style={styles.btnText}>Recenter</Text>
          </TouchableOpacity>
          <TouchableOpacity
            style={styles.viewerBtn}
            onPress={() =>
              void updateAndSave({
                ...settings,
                lens: { ...settings.lens, showTestGrid: !settings.lens.showTestGrid },
              })
            }>
            <Text style={styles.btnText}>
              {settings.lens.showTestGrid ? 'Video Mode' : 'Test Grid'}
            </Text>
          </TouchableOpacity>
          <TouchableOpacity style={styles.exitBtn} onPress={exitHeadsetView}>
            <Text style={styles.btnText}>Exit</Text>
          </TouchableOpacity>
        </View>
      </View>
    );
  }

  return (
    <SafeAreaView style={styles.container}>
      <StatusBar barStyle="light-content" backgroundColor="#192130" />
      <View style={styles.navBar}>
        {(['HOME', 'SETTINGS', 'CALIBRATION'] as const).map((t) => (
          <TouchableOpacity
            key={t}
            style={[styles.navBtn, tab === t && styles.navBtnActive]}
            onPress={() => setTab(t)}>
            <Text style={styles.navText}>{t}</Text>
          </TouchableOpacity>
        ))}
      </View>

      <ScrollView contentContainerStyle={styles.scroll}>
        {tab === 'HOME' && (
          <View>
            <Text style={styles.title}>DIY Smartphone PC VR (ETS2)</Text>
            <Text style={styles.card}>
              PC Host: {settings.pcHostIp}:{settings.signalingPort}{'\n'}
              Pairing Token: {settings.pairingToken || '(Enter in Settings)'}{'\n'}
              Phone Local/Hotspot IP: {status.hotspotIp ?? 'Not detected'}{'\n'}
              USB Tracking: {status.usbConnected ? `Connected (${status.usbMode})` : 'Disconnected'}{'\n'}
              Tracking Active: {status.trackingActive ? `Yes (${status.sensorMode})` : `No (${status.sensorMode})`}{'\n'}
              WebRTC Stream: {status.streamState}{'\n'}
              Video Frames: {status.framesRendered} rendered / {status.framesDecoded} decoded ({status.videoWidth}x{status.videoHeight}){'\n'}
              Decoder ({status.decoderSource}): {status.decoderName ?? 'None'} ({status.isHardwareDecoder ? 'HW' : 'SW/None'}){'\n'}
              Error: {status.lastError ?? 'None'}
            </Text>

            <Text style={styles.note}>{permissionNote}</Text>
            <TouchableOpacity style={styles.btnSecondary} onPress={requestRequiredPermissions}>
              <Text style={styles.btnText}>Check / Grant Permissions</Text>
            </TouchableOpacity>
            <TouchableOpacity style={styles.btnPrimary} onPress={handleStart}>
              <Text style={styles.btnText}>Start Stream & Tracking</Text>
            </TouchableOpacity>
            <TouchableOpacity style={styles.btnSecondary} onPress={enterHeadsetView}>
              <Text style={styles.btnText}>Enter Headset View (Landscape)</Text>
            </TouchableOpacity>
            <TouchableOpacity style={styles.btnSecondary} onPress={handleUnpair}>
              <Text style={styles.btnText}>Unpair Session</Text>
            </TouchableOpacity>
            <TouchableOpacity style={styles.btnDanger} onPress={handleStop}>
              <Text style={styles.btnText}>Stop Safely</Text>
            </TouchableOpacity>
          </View>
        )}

        {tab === 'SETTINGS' && (
          <View>
            <Text style={styles.title}>Connection & Pairing</Text>
            <Text style={styles.label}>PC Hotspot IP</Text>
            <TextInput
              style={styles.input}
              value={settings.pcHostIp}
              onChangeText={(v) => void updateAndSave({ ...settings, pcHostIp: v })}
            />
            <Text style={styles.label}>Signaling Port</Text>
            <TextInput
              style={styles.input}
              keyboardType="numeric"
              value={String(settings.signalingPort)}
              onChangeText={(v) =>
                void updateAndSave({ ...settings, signalingPort: parseInt(v, 10) || 8088 })
              }
            />
            <Text style={styles.label}>Session Pairing Token (shown in PC console)</Text>
            <TextInput
              style={styles.input}
              autoCapitalize="characters"
              placeholder="e.g. X7K9M2P4"
              placeholderTextColor="#6E7C94"
              value={settings.pairingToken}
              onChangeText={(v) => void updateAndSave({ ...settings, pairingToken: v.toUpperCase() })}
            />

            <Text style={styles.sectionTitle}>Head Tracking Controls</Text>
            <TouchableOpacity
              style={styles.btnSecondary}
              onPress={() =>
                void updateAndSave({
                  ...settings,
                  tracking: {
                    ...settings.tracking,
                    mode: settings.tracking.mode === 'DIRECT_1_TO_1' ? 'SENSITIVITY' : 'DIRECT_1_TO_1',
                  },
                })
              }>
              <Text style={styles.btnText}>Mode: {settings.tracking.mode} (Tap to toggle)</Text>
            </TouchableOpacity>

            <StepperRow
              label="Yaw Sensitivity"
              valueText={settings.tracking.yawSensitivity.toFixed(1)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, yawSensitivity: clampSensitivity(settings.tracking.yawSensitivity - 0.1) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, yawSensitivity: clampSensitivity(settings.tracking.yawSensitivity + 0.1) },
                })
              }
            />
            <StepperRow
              label="Pitch Sensitivity"
              valueText={settings.tracking.pitchSensitivity.toFixed(1)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, pitchSensitivity: clampSensitivity(settings.tracking.pitchSensitivity - 0.1) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, pitchSensitivity: clampSensitivity(settings.tracking.pitchSensitivity + 0.1) },
                })
              }
            />
            <StepperRow
              label="Roll Sensitivity"
              valueText={settings.tracking.rollSensitivity.toFixed(1)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, rollSensitivity: clampSensitivity(settings.tracking.rollSensitivity - 0.1) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, rollSensitivity: clampSensitivity(settings.tracking.rollSensitivity + 0.1) },
                })
              }
            />
            <StepperRow
              label="Dead Zone (deg)"
              valueText={settings.tracking.deadZoneDeg.toFixed(1)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, deadZoneDeg: clampRange(settings.tracking.deadZoneDeg - 0.1, 0, 5, 0.1) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, deadZoneDeg: clampRange(settings.tracking.deadZoneDeg + 0.1, 0, 5, 0.1) },
                })
              }
            />
            <StepperRow
              label="Smoothing Alpha"
              valueText={settings.tracking.smoothingAlpha.toFixed(2)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, smoothingAlpha: clampRange(settings.tracking.smoothingAlpha - 0.05, 0, 0.95, 0.05) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  tracking: { ...settings.tracking, smoothingAlpha: clampRange(settings.tracking.smoothingAlpha + 0.05, 0, 0.95, 0.05) },
                })
              }
            />

            <View style={styles.row}>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    tracking: { ...settings.tracking, invertYaw: !settings.tracking.invertYaw },
                  })
                }>
                <Text style={styles.btnText}>Inv Yaw: {settings.tracking.invertYaw ? 'ON' : 'OFF'}</Text>
              </TouchableOpacity>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    tracking: { ...settings.tracking, invertPitch: !settings.tracking.invertPitch },
                  })
                }>
                <Text style={styles.btnText}>Inv Pitch: {settings.tracking.invertPitch ? 'ON' : 'OFF'}</Text>
              </TouchableOpacity>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    tracking: { ...settings.tracking, invertRoll: !settings.tracking.invertRoll },
                  })
                }>
                <Text style={styles.btnText}>Inv Roll: {settings.tracking.invertRoll ? 'ON' : 'OFF'}</Text>
              </TouchableOpacity>
            </View>

            <Text style={styles.sectionTitle}>Optics & Headset Profile (Duplicated Mono)</Text>
            <View style={styles.row}>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    lens: { ...settings.lens, k1: 0.22, k2: 0.12, scale: 0.95, ipdOffsetPx: 80 },
                  })
                }>
                <Text style={styles.btnText}>Cardboard Preset</Text>
              </TouchableOpacity>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    lens: { ...settings.lens, k1: 0.1, k2: 0.04, scale: 1.75, ipdOffsetPx: 112 },
                  })
                }>
                <Text style={styles.btnText}>Jio-Style Preset</Text>
              </TouchableOpacity>
            </View>
            <StepperRow
              label="IPD Offset (px)"
              valueText={String(settings.lens.ipdOffsetPx)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, ipdOffsetPx: clampRange(settings.lens.ipdOffsetPx - 8, -120, 240, 4) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, ipdOffsetPx: clampRange(settings.lens.ipdOffsetPx + 8, -120, 240, 4) },
                })
              }
            />
            <StepperRow
              label="Scale"
              valueText={settings.lens.scale.toFixed(2)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, scale: clampRange(settings.lens.scale - 0.05, 0.5, 2.5, 0.05) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, scale: clampRange(settings.lens.scale + 0.05, 0.5, 2.5, 0.05) },
                })
              }
            />
            <StepperRow
              label="Distortion k1"
              valueText={settings.lens.k1.toFixed(2)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, k1: clampRange(settings.lens.k1 - 0.02, 0, 0.8, 0.02) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, k1: clampRange(settings.lens.k1 + 0.02, 0, 0.8, 0.02) },
                })
              }
            />
            <StepperRow
              label="Brightness"
              valueText={settings.lens.brightness.toFixed(2)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, brightness: clampRange(settings.lens.brightness - 0.05, 0.4, 1.5, 0.05) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, brightness: clampRange(settings.lens.brightness + 0.05, 0.4, 1.5, 0.05) },
                })
              }
            />
            <StepperRow
              label="Crop (%)"
              valueText={String(settings.lens.cropPercent)}
              onMinus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, cropPercent: clampRange(settings.lens.cropPercent - 1, 0, 20, 1) },
                })
              }
              onPlus={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, cropPercent: clampRange(settings.lens.cropPercent + 1, 0, 20, 1) },
                })
              }
            />
            <TouchableOpacity
              style={styles.btnSecondary}
              onPress={() =>
                void updateAndSave({
                  ...settings,
                  lens: { ...settings.lens, showTestGrid: !settings.lens.showTestGrid },
                })
              }>
              <Text style={styles.btnText}>
                Alignment Test Grid: {settings.lens.showTestGrid ? 'ON' : 'OFF'}
              </Text>
            </TouchableOpacity>
          </View>
        )}

        {tab === 'CALIBRATION' && (
          <View>
            <Text style={styles.title}>Calibration & Recenter</Text>
            <Text style={styles.note}>
              Hold the headset facing forward in your neutral driving posture and tap Recenter.
              Sensor Mode: {status.sensorMode}
            </Text>
            <TouchableOpacity
              style={styles.btnPrimary}
              onPress={() => void nativeMod?.recenterOrientation()}>
              <Text style={styles.btnText}>Recenter Neutral Orientation</Text>
            </TouchableOpacity>
          </View>
        )}
      </ScrollView>
    </SafeAreaView>
  );
}

const ANDROID_TOP_INSET =
  Platform.OS === 'android' ? Math.max(StatusBar.currentHeight ?? 36, 36) + 12 : 0;

const styles = StyleSheet.create({
  container: { flex: 1, backgroundColor: '#10141C', paddingTop: ANDROID_TOP_INSET },
  viewerContainer: { flex: 1, backgroundColor: '#000' },
  viewerOverlayTop: { position: 'absolute', top: 10, left: 16, right: 16, alignItems: 'center' },
  viewerOverlayBottom: {
    position: 'absolute',
    bottom: 14,
    left: 16,
    right: 16,
    flexDirection: 'row',
    justifyContent: 'center',
    gap: 12,
  },
  viewerBtn: { backgroundColor: 'rgba(43, 89, 195, 0.85)', paddingVertical: 8, paddingHorizontal: 14, borderRadius: 6 },
  navBar: { flexDirection: 'row', padding: 8, backgroundColor: '#192130' },
  navBtn: { flex: 1, padding: 10, alignItems: 'center', borderRadius: 6 },
  navBtnActive: { backgroundColor: '#2B59C3' },
  navText: { color: '#FFF', fontWeight: '600' },
  scroll: { padding: 16, paddingBottom: 40 },
  title: { color: '#FFF', fontSize: 20, fontWeight: '700', marginBottom: 12 },
  sectionTitle: { color: '#FFF', fontSize: 17, fontWeight: '700', marginTop: 20, marginBottom: 6 },
  card: { color: '#D8E3F0', backgroundColor: '#1A2233', padding: 14, borderRadius: 8, marginBottom: 12, lineHeight: 22 },
  note: { color: '#9BB0C9', marginBottom: 10 },
  label: { color: '#D8E3F0', marginTop: 8, marginBottom: 4 },
  input: { backgroundColor: '#1A2233', color: '#FFF', padding: 10, borderRadius: 6 },
  stepperRow: { flexDirection: 'row', justifyContent: 'space-between', alignItems: 'center', marginTop: 8 },
  row: { flexDirection: 'row', flexWrap: 'wrap', gap: 8, marginTop: 6 },
  smallBtn: { backgroundColor: '#2B59C3', paddingVertical: 8, paddingHorizontal: 14, borderRadius: 6, alignItems: 'center' },
  btnPrimary: { backgroundColor: '#2B59C3', padding: 14, borderRadius: 8, alignItems: 'center', marginTop: 10 },
  btnSecondary: { backgroundColor: '#2B3648', padding: 14, borderRadius: 8, alignItems: 'center', marginTop: 10 },
  btnDanger: { backgroundColor: '#A83232', padding: 14, borderRadius: 8, alignItems: 'center', marginTop: 10 },
  exitBtn: { backgroundColor: 'rgba(168, 50, 50, 0.9)', paddingVertical: 8, paddingHorizontal: 16, borderRadius: 6 },
  btnText: { color: '#FFF', fontWeight: '600' },
  monoBadge: { color: '#FFD166', backgroundColor: 'rgba(0,0,0,0.65)', fontWeight: '700', textAlign: 'center', padding: 6, borderRadius: 4 },
  viewerSub: { color: '#EEE', backgroundColor: 'rgba(0,0,0,0.55)', paddingHorizontal: 8, paddingVertical: 2, marginTop: 4, borderRadius: 4, fontSize: 12 },
});
