import React, { useEffect, useState } from 'react';
import {
  AppState,
  AppStateStatus,
  PermissionsAndroid,
  Platform,
  SafeAreaView,
  ScrollView,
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
import {
  AppSettings,
  clampSensitivity,
  DEFAULT_SETTINGS,
  loadPersistedSettings,
  savePersistedSettings,
} from './src/state/settingsStore';

type ScreenTab = 'HOME' | 'SETTINGS' | 'CALIBRATION' | 'VIEWER';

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
    void loadPersistedSettings(nativeMod).then(setSettings);
    void refreshStatus();

    const sub = AppState.addEventListener('change', (nextState: AppStateStatus) => {
      if (nextState !== 'active' && nativeMod) {
        void nativeMod.stopTracking();
        void nativeMod.stopVideoStream();
      } else if (nextState === 'active') {
        void refreshStatus();
      }
    });
    return () => sub.remove();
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
    await savePersistedSettings(nativeMod, next);
  };

  const handleStart = async () => {
    if (!nativeMod) return;
    await nativeMod.startTracking(settings.tracking);
    await nativeMod.startVideoStream(settings.pcHostIp, settings.signalingPort, settings.rtpPort);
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
      <SafeAreaView style={styles.viewerContainer}>
        <Text style={styles.monoBadge}>
          Duplicated mono: same image to both eyes; no true stereoscopic depth.
        </Text>
        <Text style={styles.viewerSub}>
          Stream: {status.streamState} | Decoder: {status.decoderName ?? 'None'}
        </Text>
        <TouchableOpacity style={styles.exitBtn} onPress={exitHeadsetView}>
          <Text style={styles.btnText}>Exit Headset View</Text>
        </TouchableOpacity>
      </SafeAreaView>
    );
  }

  return (
    <SafeAreaView style={styles.container}>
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
              PC Host IP: {settings.pcHostIp}:{settings.signalingPort}{'\n'}
              Hotspot IP: {status.hotspotIp ?? 'Not detected'}{'\n'}
              USB Tracking: {status.usbConnected ? `Connected (${status.usbMode})` : 'Disconnected'}{'\n'}
              Video Stream: {status.streamState}{'\n'}
              Decoder: {status.decoderName ?? 'None'} ({status.isHardwareDecoder ? 'HW' : 'SW/None'}){'\n'}
              Sensors: {status.sensorAvailable ? 'Available' : 'Unavailable'}{'\n'}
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
            <TouchableOpacity style={styles.btnDanger} onPress={handleStop}>
              <Text style={styles.btnText}>Stop Safely</Text>
            </TouchableOpacity>
          </View>
        )}

        {tab === 'SETTINGS' && (
          <View>
            <Text style={styles.title}>Connection & Tracking Settings</Text>
            <Text style={styles.label}>PC Hotspot IP</Text>
            <TextInput
              style={styles.input}
              value={settings.pcHostIp}
              onChangeText={(v) => void updateAndSave({ ...settings, pcHostIp: v })}
            />
            <Text style={styles.label}>
              Mode: {settings.tracking.mode} (Tap to toggle)
            </Text>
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
              <Text style={styles.btnText}>Toggle Direct 1:1 / Sensitivity Mode</Text>
            </TouchableOpacity>
            <Text style={styles.label}>
              Yaw Sensitivity: {settings.tracking.yawSensitivity.toFixed(1)}
            </Text>
            <View style={styles.row}>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    tracking: {
                      ...settings.tracking,
                      yawSensitivity: clampSensitivity(settings.tracking.yawSensitivity - 0.1),
                    },
                  })
                }>
                <Text style={styles.btnText}>-0.1</Text>
              </TouchableOpacity>
              <TouchableOpacity
                style={styles.smallBtn}
                onPress={() =>
                  void updateAndSave({
                    ...settings,
                    tracking: {
                      ...settings.tracking,
                      yawSensitivity: clampSensitivity(settings.tracking.yawSensitivity + 0.1),
                    },
                  })
                }>
                <Text style={styles.btnText}>+0.1</Text>
              </TouchableOpacity>
            </View>
          </View>
        )}

        {tab === 'CALIBRATION' && (
          <View>
            <Text style={styles.title}>Calibration & Recenter</Text>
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

const styles = StyleSheet.create({
  container: { flex: 1, backgroundColor: '#10141C' },
  viewerContainer: { flex: 1, backgroundColor: '#000', justifyContent: 'center', alignItems: 'center' },
  navBar: { flexDirection: 'row', padding: 8, backgroundColor: '#192130' },
  navBtn: { flex: 1, padding: 10, alignItems: 'center', borderRadius: 6 },
  navBtnActive: { backgroundColor: '#2B59C3' },
  navText: { color: '#FFF', fontWeight: '600' },
  scroll: { padding: 16 },
  title: { color: '#FFF', fontSize: 20, fontWeight: '700', marginBottom: 12 },
  card: { color: '#D8E3F0', backgroundColor: '#1A2233', padding: 14, borderRadius: 8, marginBottom: 12, lineHeight: 22 },
  note: { color: '#9BB0C9', marginBottom: 10 },
  label: { color: '#D8E3F0', marginTop: 10, marginBottom: 4 },
  input: { backgroundColor: '#1A2233', color: '#FFF', padding: 10, borderRadius: 6 },
  row: { flexDirection: 'row', gap: 10, marginTop: 6 },
  smallBtn: { backgroundColor: '#2B59C3', padding: 10, borderRadius: 6, minWidth: 60, alignItems: 'center' },
  btnPrimary: { backgroundColor: '#2B59C3', padding: 14, borderRadius: 8, alignItems: 'center', marginTop: 10 },
  btnSecondary: { backgroundColor: '#2B3648', padding: 14, borderRadius: 8, alignItems: 'center', marginTop: 10 },
  btnDanger: { backgroundColor: '#A83232', padding: 14, borderRadius: 8, alignItems: 'center', marginTop: 10 },
  exitBtn: { backgroundColor: '#A83232', padding: 12, borderRadius: 8, marginTop: 20 },
  btnText: { color: '#FFF', fontWeight: '600' },
  monoBadge: { color: '#FFD166', fontWeight: '700', textAlign: 'center', padding: 10 },
  viewerSub: { color: '#CCC', marginTop: 8 },
});
