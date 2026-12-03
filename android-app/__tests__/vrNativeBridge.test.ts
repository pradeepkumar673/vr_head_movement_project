jest.mock('react-native', () => ({
  NativeModules: {},
  Platform: { OS: 'android' },
}));

import { createDisconnectedStatus } from '../src/native/VrNativeBridge';

describe('VrNativeBridge defaults', () => {
  it('starts with honest disconnected and unprobed decoder status', () => {
    const status = createDisconnectedStatus();
    expect(status.hotspotIp).toBeNull();
    expect(status.usbConnected).toBe(false);
    expect(status.trackingActive).toBe(false);
    expect(status.decoderName).toBeNull();
    expect(status.isHardwareDecoder).toBe(false);
    expect(status.decoderSource).toBe('NONE');
    expect(status.framesDecoded).toBe(0);
    expect(status.framesRendered).toBe(0);
    expect(status.videoWidth).toBe(0);
    expect(status.videoHeight).toBe(0);
    expect(status.streamState).toBe('DISCONNECTED');
  });
});
