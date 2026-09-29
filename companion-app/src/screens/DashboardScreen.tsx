import { useEffect, useRef, useState, useCallback, useMemo } from 'react';
import { Capacitor } from '@capacitor/core';
import 'leaflet/dist/leaflet.css';
import { MapContainer, TileLayer, Marker, Popup, useMap } from 'react-leaflet';
import L from 'leaflet';
import {
  Activity, Gauge, Navigation, Bluetooth, BluetoothOff, BluetoothSearching,
  Play, Square, MapPin, Shield, Wrench, FileText, Moon, BarChart2, Usb,
} from 'lucide-react';
import { BarChart, Bar, XAxis, YAxis, Tooltip, ResponsiveContainer, Cell } from 'recharts';
import { useHardwareSimulator } from '../simulator/useHardwareSimulator';
import { EmergencyHUD } from '../components/EmergencyHUD';
import { useApp } from '../context/AppContext';
import { bleService, type Esp32ParsedPacket, type HardwareConnectionSource } from '../services/bleService';
import { api } from '../services/api';
import SplitText from '../components/SplitText';
import GradientWaves from '../components/GradientWaves';
import { Esp32HardwareFeatures } from '../components/Esp32HardwareFeatures';
import type { RideLog } from '../types';

// Fix Leaflet default marker icon in Vite
delete (L.Icon.Default.prototype as unknown as Record<string, unknown>)._getIconUrl;
L.Icon.Default.mergeOptions({
  iconRetinaUrl: 'https://unpkg.com/leaflet@1.9.4/dist/images/marker-icon-2x.png',
  iconUrl: 'https://unpkg.com/leaflet@1.9.4/dist/images/marker-icon.png',
  shadowUrl: 'https://unpkg.com/leaflet@1.9.4/dist/images/marker-shadow.png',
});

// Stable SplitText props — module-level prevents re-animation on parent re-renders
const SPLIT_FROM = { opacity: 0, y: 14 } as const;
const SPLIT_TO   = { opacity: 1, y: 0  } as const;

// ── Helpers ─────────────────────────────────────────────────
function formatTimer(s: number): string {
  const m = Math.floor(s / 60);
  const sec = s % 60;
  return `${String(m).padStart(2, '0')}:${String(sec).padStart(2, '0')}`;
}

function daysUntil(dateStr: string): number | null {
  if (!dateStr) return null;
  return Math.ceil((new Date(dateStr).getTime() - Date.now()) / 86400000);
}

// ── Parse 19/27-byte BLE telemetry packet ───────────────────
function parseTelemetryPacket(raw: Uint8Array): {
  gForce: number; pitch: number; roll: number; speed: number;
  state: number; satellites: number; countdown: number;
  lat?: number; lng?: number;
} | null {
  if (raw.length < 19) return null;
  const dv = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
  const lat = raw.length >= 27 ? dv.getFloat32(19, true) : undefined;
  const lng = raw.length >= 27 ? dv.getFloat32(23, true) : undefined;
  return {
    gForce:     dv.getFloat32(0,  true),
    pitch:      dv.getFloat32(4,  true),
    roll:       dv.getFloat32(8,  true),
    speed:      dv.getFloat32(12, true),
    state:      dv.getUint8(16),
    satellites: dv.getUint8(17),
    countdown:  dv.getInt8(18),
    lat: lat && !isNaN(lat) && lat !== 0 ? parseFloat(lat.toFixed(6)) : undefined,
    lng: lng && !isNaN(lng) && lng !== 0 ? parseFloat(lng.toFixed(6)) : undefined,
  };
}

// ── Smooth Map Pan View Controller ───────────────────────────
function ChangeMapView({ coords }: { coords: [number, number] }) {
  const map = useMap();
  useEffect(() => {
    map.setView(coords, map.getZoom(), { animate: true });
  }, [coords, map]);
  return null;
}

// ── RSSI Signal Bars ─────────────────────────────────────────
function RssiBars({ rssi }: { rssi: number | null }) {
  if (rssi === null) return null;
  const strength = rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
  const weakSignal = strength === 1;
  return (
    <div className="rssi-bars" title={`Signal: ${rssi} dBm`}>
      {[1, 2, 3].map(b => (
        <div
          key={b}
          className="rssi-bar"
          style={{
            height: `${4 + b * 4}px`,
            background: b <= strength
              ? (weakSignal ? 'var(--accent-red)' : 'var(--text-primary)')
              : 'var(--bg-tertiary)',
          }}
        />
      ))}
    </div>
  );
}

// ── Custom recharts tooltip ──────────────────────────────────
function AnalyticsTooltip({ active, payload }: { active?: boolean; payload?: { payload: { label: string; g: number } }[] }) {
  if (!active || !payload?.length) return null;
  const d = payload[0].payload;
  return (
    <div style={{ background: 'var(--bg-elevated)', border: '1px solid var(--border-strong)', borderRadius: 8, padding: '6px 10px', fontSize: 12 }}>
      <div style={{ fontWeight: 600 }}>{d.label}</div>
      <div style={{ color: d.g > 3 ? 'var(--accent-red)' : d.g > 2 ? 'var(--accent-orange)' : 'var(--accent-green)' }}>
        Peak G: {d.g.toFixed(2)}
      </div>
    </div>
  );
}

// ── Main Component ───────────────────────────────────────────
export const DashboardScreen: React.FC = () => {
  const { user, contacts, bleStatus, setBleStatus, addRideLog, rideLogs, vehicle, settings } = useApp();
  const {
    telemetry: simTelemetry, systemState: simSystemState, countdown: simCountdown,
    triggerCrash, triggerPothole, triggerBraking, cancelAlert: simCancelAlert,
  } = useHardwareSimulator();

  // ── Demo simulation toggle: OFF by default (No fake data!) ──
  const [simulationEnabled, setSimulationEnabled] = useState(false);

  // ── ESP32 Hardware Packet State (BLE or Web Serial) ──────────
  const [hardwarePacket, setHardwarePacket] = useState<Esp32ParsedPacket | null>(null);
  const [connectionSource, setConnectionSource] = useState<HardwareConnectionSource>('none');
  const [packetCount, setPacketCount] = useState(0);

  // Active hardware connection check
  const isHardwareConnected = (bleStatus === 'connected' || connectionSource === 'serial') && hardwarePacket !== null;
  const hasActiveData = isHardwareConnected || simulationEnabled;

  // Active telemetry source: Real ESP32 when connected, simulator ONLY when simulation toggle is ON
  const telemetry = isHardwareConnected ? {
    gForce: hardwarePacket.gForce,
    pitch: hardwarePacket.pitch,
    roll: hardwarePacket.roll,
    speed: hardwarePacket.speed,
  } : simulationEnabled ? simTelemetry : {
    gForce: 0,
    pitch: 0,
    roll: 0,
    speed: 0,
  };

  // Active System State & Countdown
  const activeSystemState = isHardwareConnected ? hardwarePacket.systemState : simulationEnabled ? simSystemState : 'NORMAL';
  const activeCountdown = isHardwareConnected && hardwarePacket.countdown >= 0 ? hardwarePacket.countdown : simulationEnabled ? simCountdown : null;
  const activeSatellites = isHardwareConnected ? hardwarePacket.satellites : simulationEnabled ? 8 : 0;

  // ── Ride state ──────────────────────────────────────────────
  const [rideActive, setRideActive]   = useState(false);
  const [rideStart,  setRideStart]    = useState<number | null>(null);
  const [rideMaxG,   setRideMaxG]     = useState(0);
  const [rideEvents, setRideEvents]   = useState<string[]>([]);
  const [rideElapsed, setRideElapsed] = useState(0);   // seconds
  const [rideDistKm, setRideDistKm]   = useState(0);   // accumulated distance

  const rideMaxGRef    = useRef(rideMaxG);
  const rideEventsRef  = useRef(rideEvents);
  const rideDistKmRef  = useRef(rideDistKm);
  rideMaxGRef.current   = rideMaxG;
  rideEventsRef.current = rideEvents;
  rideDistKmRef.current = rideDistKm;

  // ── UI state ────────────────────────────────────────────────
  const [simOpen,  setSimOpen]  = useState(false);
  const [bleRssi,  setBleRssi]  = useState<number | null>(null);

  // GPS location (live via ESP32 NEO-6M GPS or browser fallback)
  const [location, setLocation] = useState({ lat: 13.0827, lng: 80.2707 }); // Chennai default
  const [hasHardwareGpsFix, setHasHardwareGpsFix] = useState(false);
  const hasHardwareGpsFixRef = useRef(false);
  hasHardwareGpsFixRef.current = hasHardwareGpsFix;

  // WakeLock ref (DND auto-mode)
  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  const wakeLockRef = useRef<any>(null);
  // Geolocation watcher cleanup ref
  const geoWatchRef = useRef<number | null>(null);

  const isEmergency = activeSystemState === 'CRASH_PENDING'
    || activeSystemState === 'CRASH_CONFIRMED'
    || activeSystemState === 'SOS_SENT';

  // ── GPS browser geolocation fallback (only active when no hardware fix) ─
  useEffect(() => {
    if (!navigator.geolocation) return;
    geoWatchRef.current = navigator.geolocation.watchPosition(
      pos => {
        // Do not override live ESP32 GPS satellite coordinates
        if (!hasHardwareGpsFixRef.current) {
          setLocation({ lat: pos.coords.latitude, lng: pos.coords.longitude });
        }
      },
      () => { /* silently keep default */ },
      { enableHighAccuracy: true, maximumAge: 10000, timeout: 15000 }
    );
    return () => {
      if (geoWatchRef.current !== null) {
        navigator.geolocation.clearWatch(geoWatchRef.current);
      }
    };
  }, []);

  // ── Auto-log incident when SOS is confirmed ──────────────────
  const prevStateRef = useRef(activeSystemState);
  useEffect(() => {
    const prev = prevStateRef.current;
    prevStateRef.current = activeSystemState;
    if (prev !== 'SOS_SENT' && activeSystemState === 'SOS_SENT' && user?.uid) {
      // Fire and forget — never block emergency UI on network errors
      api.logIncident({
        userId:    user.uid,
        type:      'CRASH_FALL',
        lat:       location.lat,
        lng:       location.lng,
        gForce:    parseFloat(rideMaxGRef.current.toFixed(2)),
        sosSent:   true,
        cancelled: false,
      }).catch(() => {});
    }
    // Log cancelled SOS
    if (prev === 'CRASH_PENDING' && activeSystemState === 'NORMAL' && user?.uid) {
      api.logIncident({
        userId:    user.uid,
        type:      'CRASH_FALL',
        lat:       location.lat,
        lng:       location.lng,
        gForce:    parseFloat(rideMaxGRef.current.toFixed(2)),
        sosSent:   false,
        cancelled: true,
        notes:     'Rider cancelled within countdown',
      }).catch(() => {});
    }
  }, [activeSystemState, user?.uid, location]);

  // ── Ingest live decoded packets from ESP32 (BLE & USB Serial) ─
  useEffect(() => {
    bleService.onParsedTelemetry((pkt: Esp32ParsedPacket) => {
      setHardwarePacket(pkt);
      setConnectionSource(pkt.source);
      setPacketCount(c => c + 1);
      if (pkt.gpsCoords && (pkt.gpsCoords.lat !== 0 || pkt.gpsCoords.lng !== 0)) {
        setLocation(pkt.gpsCoords);
        setHasHardwareGpsFix(true);
      }
    });

    bleService.onTelemetry((raw: Uint8Array) => {
      const parsed = parseTelemetryPacket(raw);
      if (parsed?.lat && parsed?.lng) {
        setLocation({ lat: parsed.lat, lng: parsed.lng });
        setHasHardwareGpsFix(true);
      }
    });
  }, []);

  // Clear hardware state when disconnected
  useEffect(() => {
    if (bleStatus !== 'connected' && connectionSource !== 'serial') {
      setHardwarePacket(null);
      setConnectionSource('none');
    }
  }, [bleStatus, connectionSource]);

  // ── Cancel Alert Handler (Sends cancel to ESP32 + local reset)
  const handleCancelAlert = useCallback(async () => {
    await bleService.sendCancel();
    simCancelAlert();
    setHardwarePacket(prev => prev ? {
      ...prev,
      systemState: 'NORMAL',
      countdown: -1,
      gForce: 1.0,
      pitch: 0,
      roll: 0,
    } : null);
  }, [simCancelAlert]);

  // ── Ride timer ──────────────────────────────────────────────
  useEffect(() => {
    if (!rideActive) { setRideElapsed(0); return; }
    const t = setInterval(() => setRideElapsed(s => s + 1), 1000);
    return () => clearInterval(t);
  }, [rideActive]);

  // ── Accumulate distance (km) every second while riding ──────
  useEffect(() => {
    if (!rideActive || !hasActiveData) { setRideDistKm(0); return; }
    const t = setInterval(() => {
      // speed in km/h → distance per second = speed / 3600
      setRideDistKm(d => parseFloat((d + telemetry.speed / 3600).toFixed(3)));
    }, 1000);
    return () => clearInterval(t);
  }, [rideActive, hasActiveData, telemetry.speed]);

  // ── Track max-G + events during active ride ─────────────────
  useEffect(() => {
    if (!rideActive || !hasActiveData) return;
    if (telemetry.gForce > rideMaxGRef.current) setRideMaxG(telemetry.gForce);
  }, [telemetry.gForce, rideActive, hasActiveData]);

  useEffect(() => {
    if (!rideActive) return;
    if (activeSystemState === 'POTHOLE' && !rideEventsRef.current.includes('Pothole'))
      setRideEvents(e => [...e, 'Pothole Detected']);
    if (activeSystemState === 'HARD_BRAKING' && !rideEventsRef.current.includes('Hard Braking'))
      setRideEvents(e => [...e, 'Hard Braking']);
    if (activeSystemState === 'SOS_SENT')
      setRideEvents(e => [...e, 'SOS Sent']);
  }, [activeSystemState, rideActive]);

  // ── RSSI polling ────────────────────────────────────────────
  useEffect(() => {
    if (bleStatus !== 'connected' && connectionSource !== 'serial') {
      bleService.stopRssiPolling();
      setBleRssi(null);
      return;
    }
    bleService.startRssiPolling(setBleRssi);
    return () => {
      bleService.stopRssiPolling();
      setBleRssi(null);
    };
  }, [bleStatus, connectionSource]);

  // ── Sync UI with hardware disconnections ────────────────────
  useEffect(() => {
    bleService.onDisconnect(() => {
      setBleStatus('disconnected');
      setConnectionSource('none');
      setHardwarePacket(null);
    });
  }, [setBleStatus]);

  // ── BLE connect handler ─────────────────────────────────────
  const handleBleConnect = useCallback(async () => {
    if (bleStatus === 'connected') {
      bleService.disconnect();
      setBleStatus('disconnected');
      setConnectionSource('none');
      setHardwarePacket(null);
      return;
    }
    setBleStatus('connecting');
    const res = await bleService.connect({ sosDuration: settings.sosDuration });
    if (res === 'connected') {
      setBleStatus('connected');
      setConnectionSource('ble');
    } else if (res === 'unsupported') {
      setBleStatus('unsupported');
    } else {
      setBleStatus('disconnected');
      if (bleService.lastError) {
        console.warn('[BLE] Connect failed:', bleService.lastError);
        const isBrowser = !Capacitor.isNativePlatform();
        const hint = isBrowser
          ? '\n\n💡 TIP: For 100% reliable real-time telemetry on PC, click the USB icon button (next to Bluetooth) to connect directly via USB cable!'
          : '';
        alert('BLE Connection Failed:\n' + bleService.lastError + hint);
      }
    }
  }, [bleStatus, setBleStatus, settings.sosDuration]);

  // ── Web Serial (USB) connect handler ────────────────────────
  const handleSerialConnect = useCallback(async () => {
    if (connectionSource === 'serial') {
      bleService.disconnectSerial();
      setConnectionSource('none');
      setHardwarePacket(null);
      return;
    }
    const res = await bleService.connectSerial();
    if (res === 'connected') {
      setConnectionSource('serial');
    }
  }, [connectionSource]);

  // ── Disconnect all hardware ─────────────────────────────────
  const handleDisconnectHardware = useCallback(() => {
    bleService.disconnect();
    setBleStatus('disconnected');
    setConnectionSource('none');
    setHardwarePacket(null);
  }, [setBleStatus]);

  // ── Push updated settings to device on sosDuration change ───
  useEffect(() => {
    if (!isHardwareConnected) return;
    bleService.sendSettings({ sosDuration: settings.sosDuration }).catch(() => {});
  }, [settings.sosDuration, isHardwareConnected]);

  // ── Start ride (acquire WakeLock = DND mode) ────────────────
  const startRide = useCallback(async () => {
    setRideActive(true);
    setRideStart(Date.now());
    setRideMaxG(hasActiveData ? (telemetry.gForce || 1.0) : 1.0);
    setRideElapsed(0);
    setRideDistKm(0);
    setRideEvents([]);
    try {
      // eslint-disable-next-line @typescript-eslint/no-explicit-any
      const nav = navigator as any;
      if (nav.wakeLock) {
        wakeLockRef.current = await nav.wakeLock.request('screen');
      }
    } catch { /* WakeLock unsupported or denied — silently continue */ }
  }, [hasActiveData, telemetry.gForce]);

  // ── Stop ride (release WakeLock) ────────────────────────────
  const stopRide = useCallback(() => {
    if (!rideStart) return;
    const log: RideLog = {
      id: crypto.randomUUID(),
      startTime: rideStart,
      endTime: Date.now(),
      maxGForce: parseFloat(rideMaxGRef.current.toFixed(2)),
      distanceKm: parseFloat(rideDistKmRef.current.toFixed(2)),
      events: rideEventsRef.current,
    };
    addRideLog(log);
    try { wakeLockRef.current?.release(); } catch { /* ignore */ }
    wakeLockRef.current = null;
    setRideActive(false);
    setRideStart(null);
  }, [rideStart, addRideLog]);

  // ── Safety score (calculated live from real ESP32 G & Roll) ──
  const safetyScore = useMemo(() => {
    if (!hasActiveData) return null;
    return Math.max(0, Math.min(100,
      100 - (telemetry.gForce - 1) * 20 - Math.abs(telemetry.roll) * 0.5
    ));
  }, [hasActiveData, telemetry.gForce, telemetry.roll]);

  // ── Reminder computations (memoized) ─────────────────────────
  const reminders = useMemo(() => {
    const totalKm = rideLogs.reduce((s, r) => s + r.distanceKm, 0);
    const kmSinceService = totalKm - (vehicle.lastServiceKm || 0);
    const kmToService = vehicle.serviceIntervalKm > 0
      ? vehicle.serviceIntervalKm - kmSinceService
      : null;
    const showServiceWarn = kmToService !== null && kmToService <= 200;
    const insuranceDays = daysUntil(vehicle.insuranceExpiry);
    const pucDays       = daysUntil(vehicle.pucExpiry);
    const showInsuranceWarn = insuranceDays !== null && insuranceDays <= 30;
    const showPucWarn       = pucDays       !== null && pucDays       <= 30;
    return { kmToService, showServiceWarn, insuranceDays, pucDays, showInsuranceWarn, showPucWarn,
             hasReminders: showServiceWarn || showInsuranceWarn || showPucWarn };
  }, [rideLogs, vehicle.lastServiceKm, vehicle.serviceIntervalKm, vehicle.insuranceExpiry, vehicle.pucExpiry]);

  const { kmToService, showServiceWarn, insuranceDays, pucDays, showInsuranceWarn, showPucWarn, hasReminders } = reminders;

  // ── Last-5-rides analytics data ─────────────────────────────
  const analyticsData = useMemo(() =>
    rideLogs.slice(0, 5).reverse().map((r, i) => ({
      label: `R${i + 1}`,
      g: r.maxGForce,
    })),
  [rideLogs]);

  // ── Derived UI (memoized) ────────────────────────────────────
  const BleIcon = bleStatus === 'connected' ? Bluetooth
    : bleStatus === 'connecting' ? BluetoothSearching
    : BluetoothOff;

  const { stateColor, stateLabel } = useMemo(() => {
    if (!hasActiveData) {
      return {
        stateColor: 'var(--text-tertiary)',
        stateLabel: 'ESP32 OFFLINE • CONNECT BLE OR USB TO STREAM SENSORS',
      };
    }

    let color = 'var(--accent-green)';
    let label = 'SYSTEM ANALYTICS & STATUS';

    if (activeSystemState === 'NORMAL') {
      color = isHardwareConnected ? 'var(--accent-green)' : 'var(--accent-purple)';
      label = isHardwareConnected
        ? `ESP32 SENTRYX LIVE • 10 HZ STREAM • ${activeSatellites} SATS LOCKED`
        : '🧪 DEMO SIMULATION MODE ACTIVE • SYNTHETIC DATA';
    } else if (activeSystemState === 'POTHOLE') {
      color = 'var(--accent-orange)';
      label = 'POTHOLE DETECTED • 2 BEEPS + LED';
    } else if (activeSystemState === 'HARD_BRAKING') {
      color = 'var(--accent-yellow)';
      label = 'HARD BRAKING DETECTED • SINGLE FLASH';
    } else if (activeSystemState === 'CRASH_PENDING') {
      color = 'var(--accent-red)';
      label = `CRASH DETECTED — SOS PENDING (${activeCountdown ?? settings.sosDuration}s)`;
    } else if (activeSystemState === 'CRASH_CONFIRMED') {
      color = 'var(--accent-red)';
      label = 'CRASH CONFIRMED — DISPATCHING ALERTS';
    } else if (activeSystemState === 'SOS_SENT') {
      color = 'var(--accent-red)';
      label = 'SOS SENT TO EMERGENCY CONTACTS';
    }

    return { stateColor: color, stateLabel: label };
  }, [hasActiveData, activeSystemState, isHardwareConnected, activeSatellites, activeCountdown, settings.sosDuration]);

  // ── Map tile URL (AMOLED-aware) ──────────────────────────────
  const mapTileUrl = settings.amoledMode
    ? 'https://{s}.basemaps.cartocdn.com/dark_all/{z}/{x}/{y}{r}.png'
    : 'https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png';

  // ── Emergency overlay ───────────────────────────────────────
  if (isEmergency) {
    return (
      <EmergencyHUD
        countdown={activeCountdown}
        sosDuration={settings.sosDuration}
        onCancel={handleCancelAlert}
        isConfirmed={activeSystemState === 'CRASH_CONFIRMED'}
        isSent={activeSystemState === 'SOS_SENT'}
        contacts={contacts}
        location={location}
      />
    );
  }

  return (
    <div className="screen" style={{ position: 'relative', minHeight: '100%' }}>

      {/* ── Background waves effect ── */}
      <div style={{ position: 'fixed', inset: 0, zIndex: 0, pointerEvents: 'none', opacity: 0.32, overflow: 'hidden', willChange: 'auto' }}>
        <GradientWaves
          horizonColor="#050508"
          waveColor="#dc2626"
          crestColor="#7c3aed"
          speed={0.2}
          amplitude={1.8}
          waveScale={0.5}
          brightness={0.8}
          opacity={0.6}
          detail="low"
          mouseInteraction={false}
        />
      </div>

      <div style={{ position: 'relative', zIndex: 1, display: 'flex', flexDirection: 'column' }}>

        {/* ── Header ── */}
        <header className="screen-header">
          {/* Left: brand + greeting */}
          <div className="screen-header-left">
            <div style={{ display: 'flex', alignItems: 'center', marginBottom: 2 }}>
              <SplitText
                text="SentryX"
                className="brand-title"
                delay={40}
                duration={0.5}
                ease="power3.out"
                splitType="chars"
                from={SPLIT_FROM}
                to={SPLIT_TO}
              />
            </div>
            <div style={{ display: 'flex', alignItems: 'center', gap: 6 }}>
              <p className="screen-subtitle">
                {rideActive ? 'Ride in progress' : `Hey, ${user?.name?.split(' ')[0] ?? 'Rider'}`}
              </p>
              {rideActive && (
                <span className="dnd-status-dot">
                  <Moon size={9} style={{ color: 'var(--accent-purple)', flexShrink: 0 }} />
                </span>
              )}
            </div>
          </div>

        {/* Right: timer + actions */}
        <div className="screen-header-right">
          {/* Ride timer chip */}
          {rideActive && (
            <span className="ride-timer-chip">{formatTimer(rideElapsed)}</span>
          )}

          {/* Ride start / stop */}
          {rideActive ? (
            <button
              id="btn-stop-ride"
              className="btn btn-danger"
              style={{ padding: '8px 14px', fontSize: '13px' }}
              onClick={stopRide}
            >
              <Square size={14} style={{ marginRight: 6 }} /> Stop
            </button>
          ) : (
            <button
              id="btn-start-ride"
              className="btn btn-primary"
              style={{ padding: '8px 14px', fontSize: '13px' }}
              onClick={startRide}
            >
              <Play size={14} style={{ marginRight: 6 }} /> Ride
            </button>
          )}

          {/* USB Serial Button */}
          <button
            id="btn-serial-connect"
            className={`ble-btn ${connectionSource === 'serial' ? 'ble-btn--connected' : ''}`}
            onClick={handleSerialConnect}
            title={connectionSource === 'serial' ? 'Disconnect USB Serial' : 'Connect ESP32 via USB Serial'}
            style={{
              background: connectionSource === 'serial' ? 'var(--accent-green)' : 'var(--bg-tertiary)',
              color: connectionSource === 'serial' ? '#ffffff' : 'var(--text-secondary)'
            }}
          >
            <Usb size={16} />
          </button>

          {/* BLE button + RSSI bars */}
          <div style={{ display: 'flex', alignItems: 'center', gap: 5 }}>
            {bleStatus === 'connected' && <RssiBars rssi={bleRssi} />}
            <button
              id="btn-ble-connect"
              className={`ble-btn ble-btn--${bleStatus}`}
              onClick={handleBleConnect}
              title={bleStatus === 'unsupported' ? 'BLE not supported in this browser' : 'Toggle BLE connection'}
            >
              <BleIcon size={18} />
            </button>
          </div>
        </div>
      </header>

      {/* ── System State Banner ── */}
      <div className="state-banner" style={{ borderColor: stateColor, color: stateColor }}>
        <Shield size={14} />
        <span>{stateLabel}</span>
        <div
          className={`state-dot${activeSystemState !== 'NORMAL' ? ' state-dot--pulse' : ''}`}
          style={{ background: stateColor }}
        />
      </div>

      {/* ── Reminder Banner (health + doc expiry) ── */}
      {hasReminders && (
        <div className="reminder-banner">
          {showServiceWarn && (
            <div className="reminder-item">
              <div
                className="reminder-dot"
                style={{ background: kmToService !== null && kmToService < 0 ? 'var(--accent-red)' : 'var(--accent-orange)' }}
              />
              <Wrench size={12} style={{ flexShrink: 0, color: 'var(--text-tertiary)' }} />
              <span>
                {kmToService !== null && kmToService < 0
                  ? `Service overdue by ${Math.round(Math.abs(kmToService))} km — visit a workshop`
                  : `Service due in ~${Math.round(kmToService!)} km`}
              </span>
            </div>
          )}
          {showInsuranceWarn && (
            <div className="reminder-item">
              <div
                className="reminder-dot"
                style={{ background: insuranceDays! < 0 ? 'var(--accent-red)' : 'var(--accent-orange)' }}
              />
              <FileText size={12} style={{ flexShrink: 0, color: 'var(--text-tertiary)' }} />
              <span>
                {insuranceDays! < 0
                  ? 'Insurance expired — renew immediately'
                  : `Insurance expires in ${insuranceDays} day${insuranceDays === 1 ? '' : 's'}`}
              </span>
            </div>
          )}
          {showPucWarn && (
            <div className="reminder-item">
              <div
                className="reminder-dot"
                style={{ background: pucDays! < 0 ? 'var(--accent-red)' : 'var(--accent-orange)' }}
              />
              <FileText size={12} style={{ flexShrink: 0, color: 'var(--text-tertiary)' }} />
              <span>
                {pucDays! < 0
                  ? 'PUC expired — renew immediately'
                  : `PUC expires in ${pucDays} day${pucDays === 1 ? '' : 's'}`}
              </span>
            </div>
          )}
        </div>
      )}

      {/* ── Telemetry Grid (Real ESP32 Values, '--' when disconnected) ── */}
      <div className="telemetry-grid">
        <div className="telem-card">
          <Gauge size={20} className="telem-icon" />
          <div className="telem-value">{hasActiveData ? telemetry.gForce.toFixed(2) : '--'}</div>
          <div className="telem-label">G-FORCE</div>
          <div style={{ fontSize: '9px', color: 'var(--text-tertiary)', marginTop: 2, letterSpacing: '0.4px' }}>
            {hasActiveData ? 'MPU6050 ACCEL' : 'NO SENSOR'}
          </div>
        </div>
        <div className="telem-card">
          <Navigation size={20} className="telem-icon" />
          <div className="telem-value">{hasActiveData ? telemetry.speed.toFixed(0) : '--'}</div>
          <div className="telem-label">KM/H</div>
          <div style={{ fontSize: '9px', color: 'var(--text-tertiary)', marginTop: 2, letterSpacing: '0.4px' }}>
            {hasActiveData ? `GPS • ${activeSatellites} SATS` : 'NO GPS'}
          </div>
        </div>
        <div className="telem-card">
          <Activity size={20} className="telem-icon" />
          <div className="telem-value">{hasActiveData ? `${Math.abs(telemetry.pitch).toFixed(0)}°` : '--'}</div>
          <div className="telem-label">PITCH</div>
          <div style={{ fontSize: '9px', color: 'var(--text-tertiary)', marginTop: 2, letterSpacing: '0.4px' }}>
            {hasActiveData ? 'LONGITUDINAL' : 'AWAITING ESP32'}
          </div>
        </div>
        <div className="telem-card">
          <Activity size={20} className="telem-icon" />
          <div className="telem-value">{hasActiveData ? `${Math.abs(telemetry.roll).toFixed(0)}°` : '--'}</div>
          <div className="telem-label">ROLL</div>
          <div style={{ fontSize: '9px', color: 'var(--text-tertiary)', marginTop: 2, letterSpacing: '0.4px' }}>
            {hasActiveData ? 'CORNERING LEAN' : 'AWAITING ESP32'}
          </div>
        </div>
      </div>

      {/* ── Safety Score ── */}
      <div className="card" style={{ margin: '0 16px', padding: '16px' }}>
        <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 10 }}>
          <div>
            <span style={{ fontSize: '13px', color: 'var(--text-secondary)', fontWeight: 600, letterSpacing: '1px' }}>SAFETY SCORE</span>
            <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', marginTop: 2 }}>
              {hasActiveData && safetyScore !== null
                ? (safetyScore >= 80 ? 'Optimal Stability' : safetyScore >= 60 ? 'Moderate Agility' : 'High G / Tilt Alert')
                : 'Awaiting live ride telemetry from ESP32'}
            </div>
          </div>
          <span style={{
            fontSize: '24px', fontWeight: 700,
            color: safetyScore !== null ? (safetyScore > 70 ? 'var(--accent-green)' : safetyScore > 40 ? 'var(--accent-orange)' : 'var(--accent-red)') : 'var(--text-tertiary)',
          }}>
            {safetyScore !== null ? safetyScore.toFixed(0) : '--'}
          </span>
        </div>
        <div className="score-bar-bg">
          <div className="score-bar-fill" style={{
            width: safetyScore !== null ? `${safetyScore}%` : '0%',
            background: safetyScore !== null ? (safetyScore > 70 ? 'var(--accent-green)' : safetyScore > 40 ? 'var(--accent-orange)' : 'var(--accent-red)') : 'transparent',
          }} />
        </div>
        {/* Ride distance while active */}
        {rideActive && (
          <div style={{ marginTop: 8, fontSize: '12px', color: 'var(--text-tertiary)', display: 'flex', gap: 12 }}>
            <span>🛣 {rideDistKm.toFixed(2)} km this ride</span>
          </div>
        )}
      </div>

      {/* ── Ride Analytics Chart (last 5 rides) ── */}
      {analyticsData.length > 0 && (
        <div className="card" style={{ margin: '12px 16px 0', padding: '14px 16px 10px' }}>
          <div style={{ display: 'flex', alignItems: 'center', gap: 6, marginBottom: 10 }}>
            <BarChart2 size={14} color="var(--accent-blue)" />
            <span style={{ fontSize: '12px', fontWeight: 700, color: 'var(--text-secondary)', letterSpacing: '0.8px' }}>
              RIDE G-FORCE HISTORY
            </span>
            <span style={{ marginLeft: 'auto', fontSize: '10px', color: 'var(--text-tertiary)' }}>last {analyticsData.length} rides</span>
          </div>
          <ResponsiveContainer width="100%" height={80}>
            <BarChart data={analyticsData} barSize={20} margin={{ top: 0, right: 0, left: -28, bottom: 0 }}>
              <XAxis dataKey="label" tick={{ fontSize: 10, fill: 'var(--text-tertiary)' }} axisLine={false} tickLine={false} />
              <YAxis tick={{ fontSize: 10, fill: 'var(--text-tertiary)' }} domain={[0, 'auto']} axisLine={false} tickLine={false} />
              <Tooltip content={<AnalyticsTooltip />} cursor={{ fill: 'rgba(255,255,255,0.04)' }} />
              <Bar dataKey="g" radius={[4, 4, 0, 0]}>
                {analyticsData.map((d, i) => (
                  <Cell
                    key={i}
                    fill={d.g > 3 ? 'var(--accent-red)' : d.g > 2 ? 'var(--accent-orange)' : 'var(--accent-green)'}
                  />
                ))}
              </Bar>
            </BarChart>
          </ResponsiveContainer>
        </div>
      )}

      {/* ── Live Map ── */}
      <div className="card" style={{ margin: '12px 16px 0', overflow: 'hidden' }}>
        <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', padding: '12px 16px', flexWrap: 'wrap', gap: 6 }}>
          <div style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
            <MapPin size={16} color="var(--accent-blue)" />
            <span style={{ fontSize: '13px', fontWeight: 600, color: 'var(--text-secondary)', letterSpacing: '1px' }}>LIVE GPS MAP</span>
            {hasHardwareGpsFix ? (
              <span style={{
                fontSize: '10px',
                padding: '2px 8px',
                borderRadius: 4,
                fontWeight: 700,
                background: 'rgba(5, 150, 105, 0.15)',
                color: 'var(--accent-green)',
                border: '1px solid rgba(5, 150, 105, 0.3)',
                display: 'flex',
                alignItems: 'center',
                gap: 4
              }}>
                🛰️ ESP32 3D-FIX ({activeSatellites} SATS)
              </span>
            ) : isHardwareConnected ? (
              <div style={{ display: 'flex', alignItems: 'center', gap: 6 }}>
                <span style={{
                  fontSize: '10px',
                  padding: '2px 8px',
                  borderRadius: 4,
                  fontWeight: 600,
                  background: 'rgba(217, 119, 6, 0.15)',
                  color: 'var(--accent-orange)',
                  border: '1px solid rgba(217, 119, 6, 0.3)'
                }}>
                  SEARCHING ({activeSatellites} SATS)
                </span>
                <button
                  onClick={async () => {
                    const ok = await bleService.sendGpsCoordinates(location.lat, location.lng);
                    if (ok) setHasHardwareGpsFix(true);
                  }}
                  title="Inject current location to ESP32 for indoor testing"
                  style={{
                    background: 'var(--bg-tertiary)',
                    border: '1px solid var(--border)',
                    borderRadius: 4,
                    padding: '2px 6px',
                    fontSize: '10px',
                    color: 'var(--accent-blue)',
                    cursor: 'pointer',
                    fontWeight: 600
                  }}
                >
                  Sync to ESP32
                </button>
              </div>
            ) : (
              <span style={{
                fontSize: '10px',
                padding: '2px 6px',
                borderRadius: 4,
                background: 'rgba(100,116,139,0.15)',
                color: 'var(--text-tertiary)'
              }}>
                BROWSER LOCATION
              </span>
            )}
          </div>
          <span style={{ fontSize: '11px', color: 'var(--text-tertiary)', fontFamily: 'monospace' }}>
            {location.lat.toFixed(6)}, {location.lng.toFixed(6)}
          </span>
        </div>
        <div style={{ height: 180, overflow: 'hidden' }}>
          <MapContainer
            center={[location.lat, location.lng]}
            zoom={14}
            style={{ height: '100%', width: '100%' }}
            zoomControl={false}
            attributionControl={false}
          >
            <ChangeMapView coords={[location.lat, location.lng]} />
            <TileLayer
              url={mapTileUrl}
              attribution='&copy; OpenStreetMap contributors'
            />
            <Marker position={[location.lat, location.lng]}>
              <Popup>
                <div style={{ fontWeight: 700, fontSize: '12px' }}>
                  {hasHardwareGpsFix ? '🛰️ ESP32 NEO-6M GPS Fix' : '📍 Current Location'}
                </div>
                <div style={{ fontSize: '11px', color: '#666', marginTop: 2 }}>
                  {location.lat.toFixed(6)}, {location.lng.toFixed(6)}
                </div>
                {hasHardwareGpsFix && (
                  <div style={{ fontSize: '10px', color: 'green', marginTop: 4, fontWeight: 600 }}>
                    Satellites Locked: {activeSatellites}
                  </div>
                )}
              </Popup>
            </Marker>
          </MapContainer>
        </div>
      </div>

      {/* ── ESP32 Hardware & TinyML Features Center ── */}
      <Esp32HardwareFeatures
        telemetry={telemetry}
        systemState={activeSystemState}
        satellites={activeSatellites}
        countdown={activeCountdown}
        bleStatus={bleStatus}
        connectionSource={isHardwareConnected ? (connectionSource === 'serial' ? 'serial' : 'ble') : 'none'}
        isSimulatedMode={simulationEnabled}
        onToggleSimulation={setSimulationEnabled}
        sma={hardwarePacket?.sma}
        jerk={hardwarePacket?.jerk}
        postStillness={hardwarePacket?.postStillness}
        mlClass={hardwarePacket?.mlClass}
        packetCount={packetCount}
        rssi={bleRssi}
        ax={hardwarePacket?.ax}
        ay={hardwarePacket?.ay}
        az={hardwarePacket?.az}
        gx={hardwarePacket?.gx}
        gy={hardwarePacket?.gy}
        gz={hardwarePacket?.gz}
        location={location}
        onConnectBle={handleBleConnect}
        onConnectSerial={handleSerialConnect}
        onDisconnect={handleDisconnectHardware}
      />

      {/* ── Hardware Simulator (collapsible, active when Demo toggle is ON) ── */}
      {simulationEnabled && (
        <div className="card" style={{ margin: '12px 16px 16px', border: '1px dashed var(--accent-purple)' }}>
          <button
            id="btn-toggle-simulator"
            className="sim-toggle"
            onClick={() => setSimOpen(o => !o)}
          >
            <span style={{ color: 'var(--accent-purple)' }}>🧪 DEMO SIMULATOR CONTROLS</span>
            <span style={{ fontSize: '12px', opacity: 0.6 }}>{simOpen ? '▲' : '▼'}</span>
          </button>
          {simOpen && (
            <div style={{ padding: '0 16px 16px', display: 'grid', gridTemplateColumns: '1fr 1fr', gap: 8 }}>
              <button id="btn-sim-pothole" className="btn" style={{ background: 'var(--accent-orange)', color: 'white', fontSize: 13 }} onClick={triggerPothole}>Pothole</button>
              <button id="btn-sim-braking" className="btn btn-secondary" style={{ fontSize: 13 }} onClick={triggerBraking}>Hard Braking</button>
              <button
                id="btn-sim-crash"
                className="btn btn-danger"
                style={{ gridColumn: '1 / -1', fontSize: 13 }}
                onClick={() => {
                  triggerCrash();
                  if (rideActive) setRideEvents(e => [...e, 'Crash Triggered']);
                }}
              >
                Simulate Crash (Trigger SOS)
              </button>
            </div>
          )}
        </div>
      )}
      </div>
    </div>
  );
};
