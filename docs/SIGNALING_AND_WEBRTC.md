# Local Signaling & H.264 Stream Specification

## Network & Privacy Rules
- **Local Hotspot Only**: Video streams strictly over the phone's local Wi-Fi hotspot (`192.168.x.x`, `172.16-31.x.x`, `10.x.x.x`, or `127.0.0.1` for tests). Public IPs and cloud TURN/STUN relays are rejected by `WebRtcSender::IsPrivateOrLoopbackIpv4`.
- **Ports**:
  - Signaling HTTP: TCP `8088` (Windows inbound private firewall rule recommended)
  - Video RTP H.264: UDP `5004` (Android client receives)
  - USB Tracking Socket: TCP `27183` via `adb forward tcp:27183 tcp:27183` (loopback only)

## Signaling Endpoint
`GET /pair?rtp_port=5004` or `POST /pair?rtp_port=5004`
Returns JSON:
```json
{
  "status": "ok",
  "codec": "H264",
  "payloadType": 96,
  "clockRate": 90000,
  "peerIp": "192.168.43.1",
  "rtpPort": 5004
}
```
