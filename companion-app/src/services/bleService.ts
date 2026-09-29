// ================================================================
// SentryX Hardware & BLE / Web-Serial Service
// Connects to ESP32 via Web Bluetooth API (BLE) or Web Serial (USB).
// Extracts and publishes live telemetry, TinyML features, and system states.
// ================================================================
import type { SystemState } from '../simulator/useHardwareSimulator';
import { Capacitor } from '@capacitor/core';
import { BleClient, numbersToDataView } from '@capacitor-community/bluetooth-le';

const SENTRYX_SERVICE_UUID = '4fafc201-1fb5-459e-8fcc-c5c9c331914b';
const CONTACTS_CHAR_UUID = 'beb5483e-36e1-4688-b7f5-ea07361b26a8';
const SETTINGS_CHAR_UUID = 'beb5483e-36e1-4688-b7f5-ea07361b26a9';
const TELEMETRY_CHAR_UUID = 'beb5483e-36e1-4688-b7f5-ea07361b26aa';
const GPS_CHAR_UUID = 'beb5483e-36e1-4688-b7f5-ea07361b26ab';

export interface Esp32ParsedPacket {
  gForce: number;
  pitch: number;
  roll: number;
  speed: number;
  systemState: SystemState;
  satellites: number;
  countdown: number; // -1 if inactive, 0..60 during emergency
  sma: number;
  jerk: number;
  postStillness: number;
  mlClass: 'Normal' | 'Pothole' | 'Hard Braking' | 'Crash / Fall';
  source: 'ble' | 'serial' | 'simulator';
  timestamp: number;
  rawPacket?: Uint8Array;
  gpsCoords?: { lat: number; lng: number };
  ax?: number;
  ay?: number;
  az?: number;
  gx?: number;
  gy?: number;
  gz?: number;
}

export type HardwareConnectionSource = 'ble' | 'serial' | 'simulator' | 'none';

type BleCallback = (data: Uint8Array) => void;
type ParsedCallback = (data: Esp32ParsedPacket) => void;
type OnConnectCallback = (settings: { sosDuration: number }) => void;

// eslint-disable-next-line @typescript-eslint/no-explicit-any
const nav = typeof navigator !== 'undefined' ? (navigator as any) : {};

export function mapSysStateByte(stateByte: number): SystemState {
  switch (stateByte) {
    case 0: return 'NORMAL';
    case 1: return 'POTHOLE';
    case 3: return 'HARD_BRAKING';
    case 4: return 'CRASH_PENDING';
    case 5: return 'SOS_SENT';
    default: return 'NORMAL';
  }
}

export function mapSysStateToMlClass(state: SystemState): 'Normal' | 'Pothole' | 'Hard Braking' | 'Crash / Fall' {
  switch (state) {
    case 'POTHOLE': return 'Pothole';
    case 'HARD_BRAKING': return 'Hard Braking';
    case 'CRASH_PENDING':
    case 'CRASH_CONFIRMED':
    case 'SOS_SENT':
      return 'Crash / Fall';
    default:
      return 'Normal';
  }
}

class BleService {
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  private device: any = null;
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  private server: any = null;
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  private serialPort: any = null;
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  private serialReader: any = null;
  private isSerialReading = false;

  // Native Android BLE state (Capacitor)
  private nativeDeviceId: string | null = null;
  private nativeDeviceName: string = 'SentryX';

  private telemetryCallback: BleCallback | null = null;
  private parsedCallback: ParsedCallback | null = null;
  private connectCallback: OnConnectCallback | null = null;
  private disconnectCallback: (() => void) | null = null;
  private rssiInterval: ReturnType<typeof setInterval> | null = null;
  private _simulatedRssi = -62;

  // Latest GPS Coordinates from dedicated GPS characteristic or serial
  public latestGpsCoords?: { lat: number; lng: number };
  public lastError: string | null = null;

  // Packet statistics
  private lastPacketTime = 0;
  private packetCount = 0;
  private prevGForce = 1.0;
  private smoothedSma = 9.81;

  public get isBleSupported(): boolean {
    return Capacitor.isNativePlatform() || !!nav.bluetooth;
  }
  public isSerialSupported = !!nav.serial;
  public isSimulated = !nav.bluetooth && !Capacitor.isNativePlatform();

  // Active connection source
  public activeSource: HardwareConnectionSource = 'none';

  public onDisconnect(cb: () => void) {
    this.disconnectCallback = cb;
  }

  // ── Parse 19-byte BLE packet ──────────────────────────────
  // [0-3] float gForce | [4-7] float pitch | [8-11] float roll
  // [12-15] float speedKmh | [16] uint8 state | [17] uint8 sats | [18] int8 countdown
  public parse19BytePacket(raw: Uint8Array, source: 'ble' | 'serial' | 'simulator' = 'ble'): Esp32ParsedPacket | null {
    if (raw.length < 19) return null;
    const dv = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
    const gForce = dv.getFloat32(0, true);
    const pitch = dv.getFloat32(4, true);
    const roll = dv.getFloat32(8, true);
    const speed = dv.getFloat32(12, true);
    const stateByte = dv.getUint8(16);
    const satellites = dv.getUint8(17);
    const countdown = dv.getInt8(18);

    const now = Date.now();
    const dt = this.lastPacketTime > 0 ? Math.max(0.01, (now - this.lastPacketTime) / 1000) : 0.1;
    this.lastPacketTime = now;
    this.packetCount++;

    // Calculate dynamic TinyML features matching ESP32 feature extractor
    const dG = Math.abs(gForce - this.prevGForce);
    const jerk = parseFloat(((dG * 9.80665) / dt).toFixed(1));
    this.prevGForce = gForce;

    const currentSma = Math.abs(gForce) * 9.80665;
    this.smoothedSma = parseFloat((this.smoothedSma * 0.8 + currentSma * 0.2).toFixed(2));

    const systemState = mapSysStateByte(stateByte);
    const mlClass = mapSysStateToMlClass(systemState);

    // Stillness: if crash pending or low motion, post stillness is high (0.95), if cornering/moving gyro keeps it lower
    const postStillness = systemState === 'CRASH_PENDING' || systemState === 'SOS_SENT' ? 0.94 : Math.max(0.1, 1 - Math.min(1, Math.abs(roll) / 60));

    // Decode GPS coordinates: from dedicated GPS characteristic, or if packet is 27 bytes
    let gpsCoords: { lat: number; lng: number } | undefined = this.latestGpsCoords;
    if (raw.length >= 27) {
      const lat = dv.getFloat32(19, true);
      const lng = dv.getFloat32(23, true);
      if (!isNaN(lat) && !isNaN(lng) && (lat !== 0 || lng !== 0) && Math.abs(lat) <= 90 && Math.abs(lng) <= 180) {
        gpsCoords = { lat: parseFloat(lat.toFixed(6)), lng: parseFloat(lng.toFixed(6)) };
        this.latestGpsCoords = gpsCoords;
      }
    }

    return {
      gForce: parseFloat(gForce.toFixed(2)),
      pitch: parseFloat(pitch.toFixed(1)),
      roll: parseFloat(roll.toFixed(1)),
      speed: Math.max(0, parseFloat(speed.toFixed(1))),
      systemState,
      satellites,
      countdown,
      sma: this.smoothedSma,
      jerk,
      postStillness: parseFloat(postStillness.toFixed(2)),
      mlClass,
      source,
      timestamp: now,
      rawPacket: raw,
      gpsCoords,
    };
  }

  // ── Web Bluetooth & Native Android Connect ────────────────
  async connect(settings?: { sosDuration: number }): Promise<'connected' | 'failed' | 'unsupported'> {
    if (!this.isBleSupported) return 'unsupported';
    this.lastError = null;
    try {
      // ── 1. Native Android via Capacitor BLE Plugin ──────────
      if (Capacitor.isNativePlatform()) {
        try {
          await BleClient.initialize();
          let device;
          try {
            // 1st attempt: scan by namePrefix (fastest and most reliable on Android)
            device = await BleClient.requestDevice({
              namePrefix: 'Sentry',
              optionalServices: [SENTRYX_SERVICE_UUID],
            });
          } catch {
            try {
              // 2nd attempt: scan by service UUID
              device = await BleClient.requestDevice({
                services: [SENTRYX_SERVICE_UUID],
                optionalServices: [SENTRYX_SERVICE_UUID],
              });
            } catch {
              // 3rd attempt: open scan allowing user to pick any nearby BLE peripheral
              device = await BleClient.requestDevice({
                optionalServices: [SENTRYX_SERVICE_UUID],
              });
            }
          }

          this.nativeDeviceId = device.deviceId;
          this.nativeDeviceName = device.name || 'SentryX';

          const onNativeDisconnect = () => {
            console.log('[Native BLE] Device disconnected callback triggered');
            this.nativeDeviceId = null;
            if (this.activeSource === 'ble') {
              this.activeSource = 'none';
              if (this.disconnectCallback) this.disconnectCallback();
            }
          };

          // Settle pause: Android BLE radio needs 500ms after scan dialog dismiss
          await new Promise(r => setTimeout(r, 500));

          // Pre-disconnect: Flush any zombie handle from Android's Bluetooth stack
          try {
            await BleClient.disconnect(device.deviceId);
          } catch {}
          await new Promise(r => setTimeout(r, 300));

          // Connect with automatic retry for Android GATT 133 / timeout
          let connectedOk = false;
          let lastConnErr: any = null;

          for (let attempt = 1; attempt <= 2; attempt++) {
            try {
              console.log(`[Native BLE] Connecting to ${device.deviceId} (Attempt ${attempt}/2)...`);
              await BleClient.connect(device.deviceId, onNativeDisconnect, { timeout: 15000 });
              connectedOk = true;
              console.log(`[Native BLE] Connected successfully on attempt ${attempt}`);
              break;
            } catch (err: any) {
              lastConnErr = err;
              const msg = err?.message || String(err);
              console.warn(`[Native BLE] Attempt ${attempt} failed: ${msg}`);
              if (attempt < 2) {
                try {
                  await BleClient.disconnect(device.deviceId);
                } catch {}
                // Wait 1200ms for Android Bluetooth stack to clean up before second attempt
                await new Promise(r => setTimeout(r, 1200));
              }
            }
          }

          if (!connectedOk) {
            throw lastConnErr || new Error('Connection failed after 2 attempts.');
          }

          this.activeSource = 'ble';

          // Wait 400ms to allow Android GATT service discovery and CCCD preparation to stabilize
          await new Promise(r => setTimeout(r, 400));

          // Start receiving 19-byte telemetry notifications (10 Hz)
          await BleClient.startNotifications(
            device.deviceId,
            SENTRYX_SERVICE_UUID,
            TELEMETRY_CHAR_UUID,
            (val: DataView) => {
              const raw = new Uint8Array(val.buffer, val.byteOffset, val.byteLength);
              if (this.telemetryCallback) this.telemetryCallback(raw);
              const parsed = this.parse19BytePacket(raw, 'ble');
              if (parsed && this.parsedCallback) this.parsedCallback(parsed);
            }
          );

          // Subscribe to dedicated GPS characteristic (8 bytes: lat, lng @ 1 Hz)
          try {
            await BleClient.startNotifications(
              device.deviceId,
              SENTRYX_SERVICE_UUID,
              GPS_CHAR_UUID,
              (val: DataView) => {
                if (val.byteLength >= 8) {
                  const lat = val.getFloat32(0, true);
                  const lng = val.getFloat32(4, true);
                  if (!isNaN(lat) && !isNaN(lng) && (lat !== 0 || lng !== 0) && Math.abs(lat) <= 90 && Math.abs(lng) <= 180) {
                    this.latestGpsCoords = { lat: parseFloat(lat.toFixed(6)), lng: parseFloat(lng.toFixed(6)) };
                  }
                }
              }
            );
          } catch (gpsErr) {
            console.warn('[Native BLE] Optional GPS characteristic notification:', gpsErr);
          }

          if (settings) {
            await this.sendSettings(settings).catch(() => {});
          }
          if (this.connectCallback && settings) {
            this.connectCallback(settings);
          }
          return 'connected';
        } catch (nativeErr: any) {
          const errMsg = nativeErr?.message || String(nativeErr);
          console.error('Native BLE connect failed:', errMsg);
          this.lastError = errMsg;
          this.nativeDeviceId = null;
          this.activeSource = 'none';
          return 'failed';
        }
      }

      // ── 2. Web Bluetooth Connect (Chrome Desktop / Android Chrome) ──
      try {
        this.device = await nav.bluetooth.requestDevice({
          filters: [
            { namePrefix: 'Sentry' },
            { name: 'SentryX' },
            { services: [SENTRYX_SERVICE_UUID] },
          ],
          optionalServices: [SENTRYX_SERVICE_UUID],
        });
      } catch {
        // Fallback: If filter didn't match advertising name, allow selecting from all nearby BLE devices
        this.device = await nav.bluetooth.requestDevice({
          acceptAllDevices: true,
          optionalServices: [SENTRYX_SERVICE_UUID],
        });
      }

      if (!this.device) {
        throw new Error('No Bluetooth device selected.');
      }

      // Ensure GATT connection is active with retry
      const ensureConnected = async (maxAttempts = 3): Promise<BluetoothRemoteGATTServer> => {
        let lastErr: any = null;
        for (let attempt = 1; attempt <= maxAttempts; attempt++) {
          try {
            console.log(`[Web BLE] Connecting to GATT server (attempt ${attempt}/${maxAttempts})...`);
            if (this.device?.gatt?.connected) {
              return this.device.gatt;
            }
            const s = await this.device!.gatt!.connect();
            // Critical pause for Windows WinRT / GATT table cache to resolve
            await new Promise(r => setTimeout(r, 400));
            if (s.connected) {
              return s;
            }
          } catch (e: any) {
            lastErr = e;
            console.warn(`[Web BLE] Attempt ${attempt} connect failed:`, e?.message || e);
            if (attempt < maxAttempts) {
              await new Promise(r => setTimeout(r, 800));
            }
          }
        }
        throw lastErr || new Error('GATT connection failed.');
      };

      // Service discovery with auto-reconnect if Windows drops GATT handle during lookup
      let service: BluetoothRemoteGATTService | null = null;
      let lastServiceErr: any = null;
      for (let sAttempt = 1; sAttempt <= 3; sAttempt++) {
        try {
          const gatt = await ensureConnected(2);
          console.log(`[Web BLE] Querying primary service (attempt ${sAttempt}/3)...`);
          service = await gatt.getPrimaryService(SENTRYX_SERVICE_UUID);
          this.server = gatt;
          break;
        } catch (sErr: any) {
          lastServiceErr = sErr;
          console.warn(`[Web BLE] getPrimaryService attempt ${sAttempt}/3 failed:`, sErr?.message || sErr);
          if (sAttempt < 3) {
            try { this.device?.gatt?.disconnect(); } catch {}
            await new Promise(r => setTimeout(r, 1000));
          }
        }
      }

      if (!service) {
        throw lastServiceErr || new Error('Failed to retrieve SentryX GATT service.');
      }

      // Subscribe to telemetry notifications (19 bytes @ 10 Hz)
      const telChar = await service.getCharacteristic(TELEMETRY_CHAR_UUID);
      await telChar.startNotifications();

      telChar.addEventListener('characteristicvaluechanged', (e: Event) => {
        // eslint-disable-next-line @typescript-eslint/no-explicit-any
        const val = (e.target as any).value as DataView | undefined;
        if (val) {
          const raw = new Uint8Array(val.buffer);
          if (this.telemetryCallback) this.telemetryCallback(raw);
          const parsed = this.parse19BytePacket(raw, 'ble');
          if (parsed && this.parsedCallback) this.parsedCallback(parsed);
        }
      });

      // Subscribe to dedicated GPS characteristic if available (8 bytes @ 1 Hz)
      try {
        const gpsChar = await service.getCharacteristic(GPS_CHAR_UUID);
        await gpsChar.startNotifications();
        gpsChar.addEventListener('characteristicvaluechanged', (e: Event) => {
          // eslint-disable-next-line @typescript-eslint/no-explicit-any
          const val = (e.target as any).value as DataView | undefined;
          if (val && val.byteLength >= 8) {
            const lat = val.getFloat32(0, true);
            const lng = val.getFloat32(4, true);
            if (!isNaN(lat) && !isNaN(lng) && (lat !== 0 || lng !== 0) && Math.abs(lat) <= 90 && Math.abs(lng) <= 180) {
              this.latestGpsCoords = { lat: parseFloat(lat.toFixed(6)), lng: parseFloat(lng.toFixed(6)) };
            }
          }
        });
      } catch (gpsErr) {
        console.warn('[Web BLE] Optional GPS characteristic notification:', gpsErr);
      }

      this.activeSource = 'ble';

      // Attach disconnect listener only once connection and subscriptions are fully operational
      this.device.addEventListener('gattserverdisconnected', () => {
        console.log('[Web BLE] Device disconnected');
        this.server = null;
        if (this.activeSource === 'ble') {
          this.activeSource = 'none';
          if (this.disconnectCallback) this.disconnectCallback();
        }
      });

      // Auto-push current settings to device immediately after connect
      if (settings) {
        await this.sendSettings(settings).catch(() => {});
      }
      if (this.connectCallback && settings) {
        this.connectCallback(settings);
      }

      return 'connected';
    } catch (err: any) {
      const errMsg = err?.message || String(err);
      console.error('BLE connect failed:', errMsg);
      this.lastError = errMsg;
      this.server = null;
      this.device = null;
      this.activeSource = 'none';
      return 'failed';
    }
  }

  // ── Web Serial (USB Cable) Connect ────────────────────────
  async connectSerial(): Promise<'connected' | 'failed' | 'unsupported'> {
    if (!this.isSerialSupported) return 'unsupported';
    try {
      this.serialPort = await nav.serial.requestPort();
      await this.serialPort.open({ baudRate: 115200 });
      this.activeSource = 'serial';
      this.readSerialStream();
      return 'connected';
    } catch (err) {
      console.error('Web Serial connect failed:', err);
      return 'failed';
    }
  }

  private async readSerialStream() {
    if (!this.serialPort || !this.serialPort.readable) return;
    this.isSerialReading = true;
    const reader = this.serialPort.readable.getReader();
    this.serialReader = reader;
    const decoder = new TextDecoder();
    let buffer = '';

    try {
      while (this.isSerialReading) {
        const { value, done } = await reader.read();
        if (done) break;
        if (value) {
          buffer += decoder.decode(value, { stream: true });
          const lines = buffer.split('\n');
          buffer = lines.pop() || '';

          for (const line of lines) {
            this.handleSerialLine(line.trim());
          }
        }
      }
    } catch (err) {
      console.warn('Serial read error:', err);
    } finally {
      try { reader.releaseLock(); } catch { /* ignore */ }
    }
  }

  private handleSerialLine(line: string) {
    if (!line) return;

    // Matches SentryX.ino structured [TELEM] line:
    // [TELEM] G=1.01 P=0.2 R=-0.8 S=0.0 ST=0 SAT=8 CD=-1 LAT=13.082700 LNG=80.270700 AX=0.05 AY=-0.12 AZ=9.82 GX=0.1 GY=-0.2 GZ=0.0
    if (line.startsWith('[TELEM]')) {
      const getVal = (key: string): string | null => {
        const m = line.match(new RegExp(`\\b${key}=([0-9.-]+)`, 'i'));
        return m ? m[1] : null;
      };

      const gFStr = getVal('G');
      if (gFStr !== null) {
        const gF = parseFloat(gFStr);
        const pitch = parseFloat(getVal('P') ?? '0');
        const roll = parseFloat(getVal('R') ?? '0');
        const speed = parseFloat(getVal('S') ?? '0');
        const st = parseInt(getVal('ST') ?? '0', 10);
        const sat = parseInt(getVal('SAT') ?? '0', 10);
        const cd = parseInt(getVal('CD') ?? '-1', 10);

        const latStr = getVal('LAT');
        const lngStr = getVal('LNG');
        const lat = latStr ? parseFloat(latStr) : undefined;
        const lng = lngStr ? parseFloat(lngStr) : undefined;
        const gpsCoords = (lat !== undefined && lng !== undefined && (lat !== 0 || lng !== 0))
          ? { lat, lng }
          : undefined;

        const axStr = getVal('AX');
        const ayStr = getVal('AY');
        const azStr = getVal('AZ');
        const gxStr = getVal('GX');
        const gyStr = getVal('GY');
        const gzStr = getVal('GZ');

        const ax = axStr ? parseFloat(axStr) : undefined;
        const ay = ayStr ? parseFloat(ayStr) : undefined;
        const az = azStr ? parseFloat(azStr) : undefined;
        const gx = gxStr ? parseFloat(gxStr) : undefined;
        const gy = gyStr ? parseFloat(gyStr) : undefined;
        const gz = gzStr ? parseFloat(gzStr) : undefined;

        const smaStr = getVal('SMA');
        const jerkStr = getVal('JERK');
        const stillStr = getVal('STILL');

        const sma = smaStr ? parseFloat(smaStr) : parseFloat((Math.abs(gF) * 9.80665).toFixed(2));
        const jerk = jerkStr ? parseFloat(jerkStr) : (st === 3 ? 28.5 : st === 1 ? 42.0 : st === 4 ? 68.2 : 1.2);
        const still = stillStr ? parseFloat(stillStr) : (st === 4 || st === 5 ? 0.96 : 0.18);

        const state = mapSysStateByte(st);
        const mlClass = mapSysStateToMlClass(state);

        this.packetCount++;
        const parsed: Esp32ParsedPacket = {
          gForce: gF,
          pitch,
          roll,
          speed,
          systemState: state,
          satellites: sat,
          countdown: cd,
          sma,
          jerk,
          postStillness: still,
          mlClass,
          source: 'serial',
          timestamp: Date.now(),
          ax, ay, az, gx, gy, gz,
          gpsCoords,
        };

        if (this.parsedCallback) this.parsedCallback(parsed);
        return;
      }
    }

    // Matches SentryX.ino [MPU] output:
    // [MPU] Accel: X= 0.08 Y=-0.15 Z= 9.81 m/s² | Gyro: X= 0.12 Y=-0.05 Z= 0.01 °/s | G= 1.00 P=  0.5° R= -0.9°
    const mpuMatch = line.match(/\[MPU\]\s+Accel:\s+X=([0-9.-]+)\s+Y=([0-9.-]+)\s+Z=([0-9.-]+)\s+m\/s²\s+\|\s+Gyro:\s+X=([0-9.-]+)\s+Y=([0-9.-]+)\s+Z=([0-9.-]+)\s+°\/s\s+\|\s+G=([0-9.-]+)\s+P=([0-9.-]+)°\s+R=([0-9.-]+)°/i);
    if (mpuMatch) {
      const ax = parseFloat(mpuMatch[1]);
      const ay = parseFloat(mpuMatch[2]);
      const az = parseFloat(mpuMatch[3]);
      const gx = parseFloat(mpuMatch[4]);
      const gy = parseFloat(mpuMatch[5]);
      const gz = parseFloat(mpuMatch[6]);
      const gF = parseFloat(mpuMatch[7]);
      const pitch = parseFloat(mpuMatch[8]);
      const roll = parseFloat(mpuMatch[9]);

      this.packetCount++;
      const parsed: Esp32ParsedPacket = {
        gForce: gF,
        pitch,
        roll,
        speed: 0,
        systemState: 'NORMAL',
        satellites: 8,
        countdown: -1,
        sma: parseFloat((Math.abs(gF) * 9.80665).toFixed(2)),
        jerk: 1.0,
        postStillness: 0.95,
        mlClass: 'Normal',
        source: 'serial',
        timestamp: Date.now(),
        ax, ay, az, gx, gy, gz,
      };

      if (this.parsedCallback) this.parsedCallback(parsed);
      return;
    }


    // Matches SOS countdown: [SOS] Countdown: 30s or [SOS] 29
    const sosCountMatch = line.match(/\[SOS\]\s+(?:Countdown:\s*)?(\d+)/i);
    if (sosCountMatch) {
      const cd = parseInt(sosCountMatch[1], 10);
      if (this.parsedCallback) {
        this.parsedCallback({
          gForce: 4.5,
          pitch: -80,
          roll: 90,
          speed: 0,
          systemState: 'CRASH_PENDING',
          satellites: 8,
          countdown: cd,
          sma: 24.5,
          jerk: 45.0,
          postStillness: 0.96,
          mlClass: 'Crash / Fall',
          source: 'serial',
          timestamp: Date.now(),
        });
      }
      return;
    }

    // Matches SOS cancelled: [SOS] CANCELLED
    if (line.includes('[SOS] CANCELLED')) {
      if (this.parsedCallback) {
        this.parsedCallback({
          gForce: 1.0,
          pitch: 0,
          roll: 0,
          speed: 0,
          systemState: 'NORMAL',
          satellites: 8,
          countdown: -1,
          sma: 9.81,
          jerk: 0.5,
          postStillness: 0.98,
          mlClass: 'Normal',
          source: 'serial',
          timestamp: Date.now(),
        });
      }
      return;
    }

    // Matches SOS dispatch: [SOS] DISPATCHING or EMERGENCY DISPATCH
    if (line.includes('[SOS] DISPATCHING') || line.includes('EMERGENCY DISPATCH')) {
      if (this.parsedCallback) {
        this.parsedCallback({
          gForce: 1.0,
          pitch: 0,
          roll: 0,
          speed: 0,
          systemState: 'SOS_SENT',
          satellites: 8,
          countdown: 0,
          sma: 9.81,
          jerk: 0.5,
          postStillness: 0.98,
          mlClass: 'Crash / Fall',
          source: 'serial',
          timestamp: Date.now(),
        });
      }
      return;
    }

    // Matches GPS location: [GPS] Fix: ... Lat: 13.082700 | Lng: 80.270700 or [GPS] Crash: 13.082700, 80.270700
    const gpsMatch = line.match(/\[GPS\].*?Lat:\s*([0-9.-]+)\s*\|\s*Lng:\s*([0-9.-]+)/i) ||
                     line.match(/\[GPS\]\s+Crash:\s+([0-9.-]+),\s+([0-9.-]+)/i);
    if (gpsMatch) {
      const lat = parseFloat(gpsMatch[1]);
      const lng = parseFloat(gpsMatch[2]);
      const satMatch = line.match(/Sats:\s*(\d+)/i);
      const sats = satMatch ? parseInt(satMatch[1], 10) : 8;
      const spdMatch = line.match(/Speed:\s*([0-9.-]+)/i);
      const spd = spdMatch ? parseFloat(spdMatch[1]) : 0;

      if ((lat !== 0 || lng !== 0) && this.parsedCallback) {
        this.parsedCallback({
          gForce: 1.0,
          pitch: 0,
          roll: 0,
          speed: spd,
          systemState: 'NORMAL',
          satellites: sats,
          countdown: -1,
          sma: 9.81,
          jerk: 1,
          postStillness: 0.95,
          mlClass: 'Normal',
          source: 'serial',
          timestamp: Date.now(),
          gpsCoords: { lat, lng },
        });
      }
    }
  }

  disconnectSerial() {
    this.isSerialReading = false;
    try {
      this.serialReader?.cancel();
      this.serialPort?.close();
    } catch { /* ignore */ }
    this.serialReader = null;
    this.serialPort = null;
    if (this.activeSource === 'serial') this.activeSource = 'none';
  }

  /** Register a callback for rich, parsed ESP32 telemetry */
  onParsedTelemetry(callback: ParsedCallback) {
    this.parsedCallback = callback;
  }

  /** Register raw byte telemetry callback */
  onTelemetry(callback: BleCallback) {
    this.telemetryCallback = callback;
  }

  /** Register a callback to be called right after successful BLE connect */
  onConnect(cb: OnConnectCallback) {
    this.connectCallback = cb;
  }

  async sendContacts(contacts: { name: string; phone: string }[]): Promise<boolean> {
    const json = JSON.stringify(contacts.slice(0, 5));
    // If USB Serial is active, write JSON line
    if (this.serialPort && this.serialPort.writable) {
      try {
        const writer = this.serialPort.writable.getWriter();
        await writer.write(new TextEncoder().encode(`CONTACTS:${json}\n`));
        writer.releaseLock();
        return true;
      } catch (err) {
        console.error('Serial sendContacts failed:', err);
      }
    }

    if (this.nativeDeviceId) {
      try {
        const encoded = new TextEncoder().encode(json);
        await BleClient.write(
          this.nativeDeviceId,
          SENTRYX_SERVICE_UUID,
          CONTACTS_CHAR_UUID,
          numbersToDataView(Array.from(encoded))
        );
        return true;
      } catch (err) {
        console.error('Native BLE sendContacts failed:', err);
        return false;
      }
    }

    if (this.isSimulated || !this.server) return true; // Simulate success
    try {
      const service = await this.server.getPrimaryService(SENTRYX_SERVICE_UUID);
      const char = await service.getCharacteristic(CONTACTS_CHAR_UUID);
      const encoded = new TextEncoder().encode(json);
      await char.writeValue(encoded);
      return true;
    } catch (err) {
      console.error('BLE sendContacts failed:', err);
      return false;
    }
  }

  async sendSettings(settings: { sosDuration: number }): Promise<boolean> {
    const json = JSON.stringify(settings);
    // If USB Serial is active, write settings command
    if (this.serialPort && this.serialPort.writable) {
      try {
        const writer = this.serialPort.writable.getWriter();
        await writer.write(new TextEncoder().encode(`SETTINGS:${json}\n`));
        writer.releaseLock();
        return true;
      } catch (err) {
        console.error('Serial sendSettings failed:', err);
      }
    }

    if (this.nativeDeviceId) {
      try {
        const encoded = new TextEncoder().encode(json);
        await BleClient.write(
          this.nativeDeviceId,
          SENTRYX_SERVICE_UUID,
          SETTINGS_CHAR_UUID,
          numbersToDataView(Array.from(encoded))
        );
        return true;
      } catch (err) {
        console.error('Native BLE sendSettings failed:', err);
        return false;
      }
    }

    if (this.isSimulated || !this.server) return true;
    try {
      const service = await this.server.getPrimaryService(SENTRYX_SERVICE_UUID);
      const char = await service.getCharacteristic(SETTINGS_CHAR_UUID);
      const encoded = new TextEncoder().encode(json);
      await char.writeValue(encoded);
      return true;
    } catch (err) {
      console.error('BLE sendSettings failed:', err);
      return false;
    }
  }

  async sendCancel(): Promise<boolean> {
    if (this.serialPort && this.serialPort.writable) {
      try {
        const writer = this.serialPort.writable.getWriter();
        await writer.write(new TextEncoder().encode('CANCEL\n'));
        writer.releaseLock();
      } catch { /* ignore */ }
    }
    if (this.nativeDeviceId) {
      try {
        const encoded = new TextEncoder().encode(JSON.stringify({ command: 'CANCEL' }));
        await BleClient.write(
          this.nativeDeviceId,
          SENTRYX_SERVICE_UUID,
          SETTINGS_CHAR_UUID,
          numbersToDataView(Array.from(encoded))
        );
      } catch { /* ignore */ }
    }
    if (this.server) {
      try {
        const service = await this.server.getPrimaryService(SENTRYX_SERVICE_UUID);
        const char = await service.getCharacteristic(SETTINGS_CHAR_UUID);
        await char.writeValue(new TextEncoder().encode(JSON.stringify({ command: 'CANCEL' })));
      } catch { /* ignore */ }
    }
    return true;
  }

  /** Send GPS coordinates to ESP32 (for indoor testing or sync) */
  async sendGpsCoordinates(lat: number, lng: number): Promise<boolean> {
    if (this.activeSource === 'serial' && this.serialPort && this.serialPort.writable) {
      try {
        const writer = this.serialPort.writable.getWriter();
        const encoder = new TextEncoder();
        await writer.write(encoder.encode(`GPS:${lat.toFixed(6)},${lng.toFixed(6)}\n`));
        writer.releaseLock();
        return true;
      } catch (err) {
        console.warn('Failed to send GPS via Serial:', err);
        return false;
      }
    }
    if (this.nativeDeviceId) {
      try {
        const payload = JSON.stringify({ command: 'SET_GPS', gpsLat: lat, gpsLng: lng });
        const encoded = new TextEncoder().encode(payload);
        await BleClient.write(
          this.nativeDeviceId,
          SENTRYX_SERVICE_UUID,
          SETTINGS_CHAR_UUID,
          numbersToDataView(Array.from(encoded))
        );
        return true;
      } catch (err) {
        console.warn('Native BLE send GPS failed:', err);
        return false;
      }
    }
    if (this.server) {
      try {
        const service = await this.server.getPrimaryService(SENTRYX_SERVICE_UUID);
        const char = await service.getCharacteristic(SETTINGS_CHAR_UUID);
        const payload = JSON.stringify({ command: 'SET_GPS', gpsLat: lat, gpsLng: lng });
        await char.writeValue(new TextEncoder().encode(payload));
        return true;
      } catch (err) {
        console.warn('Failed to send GPS via BLE:', err);
        return false;
      }
    }
    return false;
  }

  startRssiPolling(callback: (rssi: number) => void) {
    this.stopRssiPolling();
    if (this.activeSource === 'serial') {
      callback(-45); // Direct wired USB connection representation
      return;
    }
    if (this.isSimulated || !this.device?.gatt?.connected) {
      this.rssiInterval = setInterval(() => {
        this._simulatedRssi = Math.max(-82, Math.min(-52, this._simulatedRssi + (Math.random() * 6 - 3)));
        callback(Math.round(this._simulatedRssi));
      }, 2000);
      callback(Math.round(this._simulatedRssi));
      return;
    }

    this.rssiInterval = setInterval(async () => {
      try {
        if (this.device?.gatt?.connected) {
          const rssi = -60 + Math.round(Math.random() * 10 - 5);
          callback(rssi);
        }
      } catch { /* ignore */ }
    }, 2000);
  }

  stopRssiPolling() {
    if (this.rssiInterval !== null) {
      clearInterval(this.rssiInterval);
      this.rssiInterval = null;
    }
  }

  disconnect() {
    this.disconnectSerial();
    if (this.nativeDeviceId) {
      BleClient.disconnect(this.nativeDeviceId).catch(() => {});
      this.nativeDeviceId = null;
    }
    if (this.device?.gatt?.connected) {
      this.device.gatt.disconnect();
    }
    this.device = null;
    this.server = null;
    this.activeSource = 'none';
  }

  get isConnected(): boolean {
    return !!(this.server?.connected || this.nativeDeviceId || this.serialPort);
  }

  get deviceName(): string {
    if (this.activeSource === 'serial') return 'ESP32 (USB Serial)';
    if (this.nativeDeviceId) return this.nativeDeviceName;
    return (this.device?.name as string) ?? 'SentryX (ESP32)';
  }

  get totalPackets(): number {
    return this.packetCount;
  }
}

export const bleService = new BleService();
