# Local Signaling & WebRTC Transport Specification

## Network & Security Rules
- **Local Hotspot Only**: `libdatachannel` (`v0.22.5`, `MbedTLS v3.6.2`) on Windows and `io.github.webrtc-sdk:android` (`125.6422.07`) on Android are configured with **empty `iceServers`** (host ICE candidates only; no public STUN/TURN servers or cloud relays).
- **Private IP Enforcement**: Signaling rejects any non-private/non-loopback source IPv4 with `HTTP 403 Forbidden`.
- **Per-Session Pairing Token & Peer Lock**:
  - `WebRtcSender::Start()` generates a random 8-character pairing token (`X-VR-Token` header or `?token=` query) unless explicitly passed via `--token`.
  - Requests without a valid token receive `HTTP 401 Unauthorized`.
  - While an active peer is connected/connecting, an offer from a different IP receives `HTTP 409 Conflict` so another device on the local network cannot silently hijack the stream.
- **Ports**:
  - WebRTC Signaling HTTP: TCP `8088` (private LAN/hotspot only)
  - WebRTC Media ICE/DTLS/SRTP: ephemeral local UDP ports negotiated in SDP
  - USB Tracking Socket: TCP `27183` via `adb forward tcp:27183 tcp:27183` (`127.0.0.1` loopback only)

## Signaling Endpoints
- `GET /health` → `{"status":"ok","transport":"webrtc","requiresToken":true}`
- `POST /offer` (header `X-VR-Token: <token>`, body `{"type":"offer","sdp":"..."}`) → `{"type":"answer","sdp":"...","codec":"H264","payloadType":96}`
- `POST /unpair` (header `X-VR-Token: <token>`) → `{"status":"unpaired"}`
