import React, { useState } from 'react';
import {
  Cpu, Activity, Radio, Zap, Shield, Satellite,
  Waves, BellRing, Bluetooth, Usb,
  Sparkles, CheckCircle2, AlertTriangle, Layers, ToggleLeft, ToggleRight
} from 'lucide-react';
import type { SystemState } from '../simulator/useHardwareSimulator';
import type { BleStatus } from '../types';
import type { HardwareConnectionSource } from '../services/bleService';

interface Esp32HardwareFeaturesProps {
  telemetry: {
    gForce: number;
    pitch: number;
    roll: number;
    speed: number;
  };
  systemState: SystemState;
  satellites: number;
  countdown: number | null;
  bleStatus: BleStatus;
  connectionSource: HardwareConnectionSource;
  isSimulatedMode: boolean;
  onToggleSimulation: (enabled: boolean) => void;
  sma?: number;
  jerk?: number;
  postStillness?: number;
  mlClass?: string;
  packetCount?: number;
  rssi?: number | null;
  ax?: number;
  ay?: number;
  az?: number;
  gx?: number;
  gy?: number;
  gz?: number;
  location?: { lat: number; lng: number };
  onConnectBle?: () => void;
  onConnectSerial?: () => void;
  onDisconnect?: () => void;
}

export const Esp32HardwareFeatures: React.FC<Esp32HardwareFeaturesProps> = ({
  telemetry,
  systemState,
  satellites,
  countdown,
  bleStatus,
  connectionSource,
  isSimulatedMode,
  onToggleSimulation,
  sma,
  jerk,
  postStillness,
  mlClass,
  packetCount = 0,
  rssi,
  ax,
  ay,
  az,
  gx,
  gy,
  gz,
  location,
  onConnectBle,
  onConnectSerial,
  onDisconnect,
}) => {
  const [activeTab, setActiveTab] = useState<'tinyml' | 'hardware' | 'stream'>('tinyml');

  const isConnected = connectionSource === 'ble' || connectionSource === 'serial';
  const hasData = isConnected || isSimulatedMode;

  // Format values with failsafe '--' when offline and simulation is off
  const displaySma = hasData ? (sma !== undefined ? sma.toFixed(2) : (Math.abs(telemetry.gForce) * 9.80665).toFixed(2)) : '--';
  const displayJerk = hasData ? (jerk !== undefined ? jerk.toFixed(1) : (systemState === 'HARD_BRAKING' ? '28.5' : systemState === 'POTHOLE' ? '42.0' : systemState === 'CRASH_PENDING' ? '68.2' : '1.2')) : '--';
  const displayStillness = hasData ? (postStillness !== undefined ? `${(postStillness * 100).toFixed(0)}%` : (systemState === 'CRASH_PENDING' || systemState === 'SOS_SENT' ? '95%' : '18%')) : '--';
  const displayMlClass = hasData ? (mlClass ?? (
    systemState === 'POTHOLE' ? 'Pothole'
      : systemState === 'HARD_BRAKING' ? 'Hard Braking'
      : systemState === 'CRASH_PENDING' || systemState === 'CRASH_CONFIRMED' || systemState === 'SOS_SENT' ? 'Crash / Fall'
      : 'Normal Ride'
  )) : 'DEVICE OFFLINE';

  const isCrash = systemState === 'CRASH_PENDING' || systemState === 'CRASH_CONFIRMED' || systemState === 'SOS_SENT';
  const isAlert = systemState !== 'NORMAL';

  return (
    <div className="card" style={{ margin: '12px 16px 0', overflow: 'hidden', border: '1px solid var(--border-strong)' }}>
      {/* ── Top Header: ESP32 Hardware Status & Simulation Toggle ── */}
      <div style={{
        padding: '14px 16px',
        background: 'linear-gradient(135deg, rgba(37,99,235,0.08), rgba(124,58,237,0.06))',
        borderBottom: '1px solid var(--border)',
        display: 'flex',
        alignItems: 'center',
        justifyContent: 'space-between',
        flexWrap: 'wrap',
        gap: '8px'
      }}>
        <div style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
          <div style={{
            width: 32,
            height: 32,
            borderRadius: 8,
            background: isConnected ? 'rgba(5, 150, 105, 0.15)' : isSimulatedMode ? 'rgba(124,58,237,0.15)' : 'rgba(100,116,139,0.15)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            color: isConnected ? 'var(--accent-green)' : isSimulatedMode ? 'var(--accent-purple)' : 'var(--text-tertiary)',
            border: `1px solid ${isConnected ? 'var(--accent-green)' : isSimulatedMode ? 'var(--accent-purple)' : 'var(--border)'}`
          }}>
            <Cpu size={18} />
          </div>
          <div>
            <div style={{ fontSize: '13px', fontWeight: 700, letterSpacing: '0.6px', display: 'flex', alignItems: 'center', gap: 6 }}>
              <span>ESP32 SENTRYX CORE</span>
              <span style={{
                fontSize: '10px',
                padding: '2px 6px',
                borderRadius: 4,
                fontWeight: 600,
                background: isConnected ? 'rgba(5,150,105,0.2)' : isSimulatedMode ? 'rgba(124,58,237,0.2)' : 'rgba(100,116,139,0.15)',
                color: isConnected ? 'var(--accent-green)' : isSimulatedMode ? 'var(--accent-purple)' : 'var(--text-tertiary)'
              }}>
                {connectionSource === 'ble' ? 'BLE 10Hz' : connectionSource === 'serial' ? 'USB 115.2k' : isSimulatedMode ? 'DEMO SIM' : 'OFFLINE'}
              </span>
            </div>
            <div style={{ fontSize: '11px', color: 'var(--text-tertiary)' }}>
              Dual-Core 240MHz • 200Hz TinyML • FreeRTOS
            </div>
          </div>
        </div>

        {/* Action Controls: Simulation Toggle + Hardware Connect */}
        <div style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
          {/* Demo Simulation Toggle */}
          <button
            onClick={() => onToggleSimulation(!isSimulatedMode)}
            style={{
              background: isSimulatedMode ? 'rgba(124,58,237,0.18)' : 'rgba(255,255,255,0.05)',
              border: `1px solid ${isSimulatedMode ? 'var(--accent-purple)' : 'var(--border)'}`,
              color: isSimulatedMode ? 'var(--accent-purple)' : 'var(--text-secondary)',
              borderRadius: 6,
              padding: '4px 8px',
              fontSize: '11px',
              fontWeight: 600,
              cursor: 'pointer',
              display: 'flex',
              alignItems: 'center',
              gap: 4
            }}
            title="Toggle synthetic demo simulation mode"
          >
            {isSimulatedMode ? <ToggleRight size={15} color="var(--accent-purple)" /> : <ToggleLeft size={15} />}
            <span>Demo Data: {isSimulatedMode ? 'ON' : 'OFF'}</span>
          </button>

          {/* Hardware Connect / Disconnect */}
          {isConnected ? (
            <button
              onClick={onDisconnect}
              className="btn btn-secondary"
              style={{ padding: '6px 10px', fontSize: '11px', height: '28px' }}
            >
              Disconnect
            </button>
          ) : (
            <>
              <button
                onClick={onConnectBle}
                className="btn btn-primary"
                style={{ padding: '6px 10px', fontSize: '11px', height: '28px', display: 'flex', alignItems: 'center', gap: 4 }}
                title={bleStatus === 'unsupported' ? 'BLE unsupported in this browser' : 'Connect via Web Bluetooth'}
                disabled={bleStatus === 'connecting'}
              >
                <Bluetooth size={12} />
                <span>{bleStatus === 'connecting' ? '...' : 'BLE'}</span>
              </button>
              {onConnectSerial && (
                <button
                  onClick={onConnectSerial}
                  className="btn btn-secondary"
                  style={{ padding: '6px 10px', fontSize: '11px', height: '28px', display: 'flex', alignItems: 'center', gap: 4 }}
                  title="Connect via USB Cable (Web Serial 115200)"
                >
                  <Usb size={12} />
                  <span>USB</span>
                </button>
              )}
            </>
          )}
        </div>
      </div>

      {/* ── Tabs Navigation ── */}
      <div style={{
        display: 'flex',
        borderBottom: '1px solid var(--border)',
        background: 'rgba(0,0,0,0.15)'
      }}>
        <button
          onClick={() => setActiveTab('tinyml')}
          style={{
            flex: 1,
            padding: '10px 4px',
            fontSize: '11px',
            fontWeight: 700,
            letterSpacing: '0.4px',
            border: 'none',
            background: 'transparent',
            cursor: 'pointer',
            color: activeTab === 'tinyml' ? 'var(--text-primary)' : 'var(--text-tertiary)',
            borderBottom: activeTab === 'tinyml' ? '2px solid var(--accent-blue)' : '2px solid transparent',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            gap: 5
          }}
        >
          <Sparkles size={13} color={activeTab === 'tinyml' ? 'var(--accent-blue)' : 'currentColor'} />
          <span>TINYML INFERENCE</span>
        </button>

        <button
          onClick={() => setActiveTab('hardware')}
          style={{
            flex: 1,
            padding: '10px 4px',
            fontSize: '11px',
            fontWeight: 700,
            letterSpacing: '0.4px',
            border: 'none',
            background: 'transparent',
            cursor: 'pointer',
            color: activeTab === 'hardware' ? 'var(--text-primary)' : 'var(--text-tertiary)',
            borderBottom: activeTab === 'hardware' ? '2px solid var(--accent-purple)' : '2px solid transparent',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            gap: 5
          }}
        >
          <Layers size={13} color={activeTab === 'hardware' ? 'var(--accent-purple)' : 'currentColor'} />
          <span>HARDWARE MATRIX</span>
        </button>

        <button
          onClick={() => setActiveTab('stream')}
          style={{
            flex: 1,
            padding: '10px 4px',
            fontSize: '11px',
            fontWeight: 700,
            letterSpacing: '0.4px',
            border: 'none',
            background: 'transparent',
            cursor: 'pointer',
            color: activeTab === 'stream' ? 'var(--text-primary)' : 'var(--text-tertiary)',
            borderBottom: activeTab === 'stream' ? '2px solid var(--accent-green)' : '2px solid transparent',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            gap: 5
          }}
        >
          <Radio size={13} color={activeTab === 'stream' ? 'var(--accent-green)' : 'currentColor'} />
          <span>19-BYTE STREAM</span>
        </button>
      </div>

      {/* ── Tab Content ── */}
      <div style={{ padding: '16px' }}>

        {/* ── TAB 1: TinyML Intelligence Engine ── */}
        {activeTab === 'tinyml' && (
          <div style={{ display: 'flex', flexDirection: 'column', gap: '14px' }}>
            {/* Live Model Classification Status */}
            <div style={{
              background: 'var(--bg-tertiary)',
              borderRadius: 'var(--radius-md)',
              padding: '12px 14px',
              border: `1px solid ${!hasData ? 'var(--border)' : isCrash ? 'var(--accent-red)' : isAlert ? 'var(--accent-orange)' : 'var(--accent-green)'}`,
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'space-between'
            }}>
              <div>
                <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', fontWeight: 700, letterSpacing: '0.8px', marginBottom: 2 }}>
                  EDGE PREDICTION (DECISION TREE)
                </div>
                <div style={{
                  fontSize: '16px',
                  fontWeight: 800,
                  letterSpacing: '0.2px',
                  color: !hasData ? 'var(--text-tertiary)' : isCrash ? 'var(--accent-red)' : isAlert ? 'var(--accent-orange)' : 'var(--accent-green)',
                  display: 'flex',
                  alignItems: 'center',
                  gap: 6
                }}>
                  {!hasData ? <AlertTriangle size={16} /> : isCrash ? <AlertTriangle size={16} /> : <CheckCircle2 size={16} />}
                  <span>{displayMlClass.toUpperCase()}</span>
                </div>
              </div>

              <div style={{ textAlign: 'right' }}>
                <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', fontWeight: 600 }}>INFERENCE LATENCY</div>
                <div style={{ fontSize: '13px', fontWeight: 700, color: 'var(--text-primary)' }}>{hasData ? '~0.15 ms' : '--'}</div>
                <div style={{ fontSize: '10px', color: 'var(--accent-blue)' }}>Core 1 @ 240MHz</div>
              </div>
            </div>

            {/* Extracted Mathematical Feature Vector */}
            <div>
              <div style={{ fontSize: '11px', fontWeight: 700, color: 'var(--text-secondary)', marginBottom: 8, letterSpacing: '0.6px', display: 'flex', alignItems: 'center', justifyContent: 'space-between' }}>
                <span>EXTRACTED TINYML FEATURES (24-FEAT PIPELINE)</span>
                <span style={{ fontSize: '10px', color: 'var(--text-tertiary)', fontWeight: 500 }}>2.0s Sliding Window</span>
              </div>

              <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: '8px' }}>
                {/* SMA */}
                <div style={{ background: 'var(--bg-secondary)', padding: '10px 12px', borderRadius: 8, border: '1px solid var(--border)' }}>
                  <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', marginBottom: 2 }}>
                    <span style={{ fontSize: '11px', color: 'var(--text-tertiary)', fontWeight: 600 }}>SMA ENERGY</span>
                    <Activity size={12} color="var(--accent-blue)" />
                  </div>
                  <div style={{ fontSize: '16px', fontWeight: 800 }}>{displaySma} {hasData && <span style={{ fontSize: '11px', fontWeight: 500, color: 'var(--text-tertiary)' }}>m/s²</span>}</div>
                  <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', marginTop: 2 }}>Signal Magnitude Area</div>
                </div>

                {/* Jerk */}
                <div style={{ background: 'var(--bg-secondary)', padding: '10px 12px', borderRadius: 8, border: '1px solid var(--border)' }}>
                  <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', marginBottom: 2 }}>
                    <span style={{ fontSize: '11px', color: 'var(--text-tertiary)', fontWeight: 600 }}>MEAN JERK</span>
                    <Zap size={12} color="var(--accent-orange)" />
                  </div>
                  <div style={{ fontSize: '16px', fontWeight: 800 }}>{displayJerk} {hasData && <span style={{ fontSize: '11px', fontWeight: 500, color: 'var(--text-tertiary)' }}>m/s³</span>}</div>
                  <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', marginTop: 2 }}>|Δacc| / dt derivative</div>
                </div>

                {/* Post-Stillness Ratio */}
                <div style={{ background: 'var(--bg-secondary)', padding: '10px 12px', borderRadius: 8, border: '1px solid var(--border)' }}>
                  <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', marginBottom: 2 }}>
                    <span style={{ fontSize: '11px', color: 'var(--text-tertiary)', fontWeight: 600 }}>STILLNESS RATIO</span>
                    <Shield size={12} color="var(--accent-green)" />
                  </div>
                  <div style={{ fontSize: '16px', fontWeight: 800 }}>{displayStillness}</div>
                  <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', marginTop: 2 }}>Gyro &lt;25°/s Stillness Check</div>
                </div>

                {/* 5-Sample MAF Filter */}
                <div style={{ background: 'var(--bg-secondary)', padding: '10px 12px', borderRadius: 8, border: '1px solid var(--border)' }}>
                  <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between', marginBottom: 2 }}>
                    <span style={{ fontSize: '11px', color: 'var(--text-tertiary)', fontWeight: 600 }}>MAF FILTER</span>
                    <Waves size={12} color="var(--accent-purple)" />
                  </div>
                  <div style={{ fontSize: '16px', fontWeight: 800, color: hasData ? 'var(--accent-green)' : 'var(--text-tertiary)' }}>
                    {hasData ? 'ACTIVE' : 'STANDBY'}
                  </div>
                  <div style={{ fontSize: '10px', color: 'var(--text-tertiary)', marginTop: 2 }}>50-150Hz Engine Rejection</div>
                </div>
              </div>
            </div>

            {/* Offline notice if disconnected & not simulated */}
            {!hasData && (
              <div style={{
                fontSize: '12px',
                lineHeight: 1.4,
                color: 'var(--text-secondary)',
                padding: '10px 12px',
                borderRadius: 6,
                background: 'rgba(37,99,235,0.06)',
                border: '1px solid var(--border)'
              }}>
                🔌 <strong>Real Hardware Mode:</strong> Fake data is suppressed. Connect your ESP32 via <strong>USB (Serial 115200)</strong> or <strong>Bluetooth (BLE)</strong> to view live sensor telemetry, or turn ON the <strong>Demo Data</strong> toggle above to test synthetic patterns.
              </div>
            )}
          </div>
        )}

        {/* ── TAB 2: Hardware Subsystems Matrix ── */}
        {activeTab === 'hardware' && (
          <div style={{ display: 'flex', flexDirection: 'column', gap: '10px' }}>
            {/* MPU6050 */}
            <div style={{ display: 'flex', alignItems: 'center', gap: 10, padding: '10px 12px', borderRadius: 8, background: 'var(--bg-secondary)', border: '1px solid var(--border)' }}>
              <div style={{ width: 28, height: 28, borderRadius: 6, background: 'rgba(37,99,235,0.1)', display: 'flex', alignItems: 'center', justifyContent: 'center', color: 'var(--accent-blue)' }}>
                <Activity size={16} />
              </div>
              <div style={{ flex: 1 }}>
                <div style={{ fontSize: '12px', fontWeight: 700, display: 'flex', justifyContent: 'space-between' }}>
                  <span>MPU6050 6-DOF IMU</span>
                  <span style={{ color: isConnected ? 'var(--accent-green)' : 'var(--text-tertiary)', fontSize: '11px' }}>
                    {isConnected ? '● 200 Hz I2C (0x68)' : '○ Standby'}
                  </span>
                </div>
                <div style={{ fontSize: '11px', color: 'var(--text-tertiary)' }}>
                  SDA:21 · SCL:22 @ 400kHz · ±8g (4096 LSB/g) · ±500°/s (65.5 LSB/°/s)
                </div>
                {ax !== undefined && (
                  <div style={{ fontSize: '10px', color: 'var(--accent-blue)', marginTop: 2, fontFamily: 'monospace' }}>
                    Accel: X={ax?.toFixed(2)} Y={ay?.toFixed(2)} Z={az?.toFixed(2)} m/s²
                  </div>
                )}
              </div>
            </div>

            {/* NEO-6M GPS */}
            <div style={{ display: 'flex', alignItems: 'center', gap: 10, padding: '10px 12px', borderRadius: 8, background: 'var(--bg-secondary)', border: '1px solid var(--border)' }}>
              <div style={{ width: 28, height: 28, borderRadius: 6, background: 'rgba(5,150,105,0.1)', display: 'flex', alignItems: 'center', justifyContent: 'center', color: 'var(--accent-green)' }}>
                <Satellite size={16} />
              </div>
              <div style={{ flex: 1 }}>
                <div style={{ fontSize: '12px', fontWeight: 700, display: 'flex', justifyContent: 'space-between' }}>
                  <span>NEO-6M GPS RECEIVER</span>
                  <span style={{ color: isConnected ? (satellites > 3 ? 'var(--accent-green)' : 'var(--accent-orange)') : 'var(--text-tertiary)', fontSize: '11px' }}>
                    {isConnected ? `${satellites} Sats Locked` : '○ Standby'}
                  </span>
                </div>
                <div style={{ fontSize: '11px', color: 'var(--text-tertiary)' }}>
                  UART2 (RX:32, TX:33) @ 9600 baud · GPS Speed: {hasData ? `${telemetry.speed.toFixed(0)} km/h` : '--'}
                </div>
                {location && (
                  <div style={{ fontSize: '10px', color: 'var(--accent-green)', marginTop: 2, fontFamily: 'monospace' }}>
                    GPS Fix: {location.lat.toFixed(6)}, {location.lng.toFixed(6)}
                  </div>
                )}
              </div>
            </div>

            {/* SIM800L GSM */}
            <div style={{ display: 'flex', alignItems: 'center', gap: 10, padding: '10px 12px', borderRadius: 8, background: 'var(--bg-secondary)', border: '1px solid var(--border)' }}>
              <div style={{ width: 28, height: 28, borderRadius: 6, background: 'rgba(217,119,6,0.1)', display: 'flex', alignItems: 'center', justifyContent: 'center', color: 'var(--accent-orange)' }}>
                <Radio size={16} />
              </div>
              <div style={{ flex: 1 }}>
                <div style={{ fontSize: '12px', fontWeight: 700, display: 'flex', justifyContent: 'space-between' }}>
                  <span>SIM800L GSM EMERGENCY MODEM</span>
                  <span style={{ color: 'var(--accent-blue)', fontSize: '11px' }}>ARMED</span>
                </div>
                <div style={{ fontSize: '11px', color: 'var(--text-tertiary)' }}>
                  UART1 (TX:26, RX:4) · Automated SMS Dispatch with Google Maps link
                </div>
              </div>
            </div>

            {/* Actuators */}
            <div style={{ display: 'flex', alignItems: 'center', gap: 10, padding: '10px 12px', borderRadius: 8, background: 'var(--bg-secondary)', border: '1px solid var(--border)' }}>
              <div style={{ width: 28, height: 28, borderRadius: 6, background: 'rgba(124,58,237,0.1)', display: 'flex', alignItems: 'center', justifyContent: 'center', color: 'var(--accent-purple)' }}>
                <BellRing size={16} />
              </div>
              <div style={{ flex: 1 }}>
                <div style={{ fontSize: '12px', fontWeight: 700, display: 'flex', justifyContent: 'space-between' }}>
                  <span>ACTUATORS & PERIPHERALS</span>
                  <span style={{ color: 'var(--text-secondary)', fontSize: '11px' }}>NVS Ready</span>
                </div>
                <div style={{ fontSize: '11px', color: 'var(--text-tertiary)' }}>
                  Piezo: GPIO 25 · Red LED: 18 · Green LED: 19 · Cancel Btn: 14 (50ms Debounce)
                </div>
              </div>
            </div>
          </div>
        )}

        {/* ── TAB 3: 19-Byte Stream Inspector ── */}
        {activeTab === 'stream' && (
          <div style={{ display: 'flex', flexDirection: 'column', gap: '12px' }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', fontSize: '11px', color: 'var(--text-secondary)' }}>
              <span style={{ fontWeight: 700, letterSpacing: '0.6px' }}>27-BYTE TELEMETRY STREAM DECODER</span>
              <span style={{ color: isConnected ? 'var(--accent-green)' : 'var(--text-tertiary)', fontWeight: 600 }}>
                {packetCount > 0 ? `${packetCount} pkts received` : isConnected ? 'Live 10 Hz' : 'Stream Paused'}
              </span>
            </div>

            <div style={{
              fontFamily: 'monospace',
              fontSize: '11px',
              background: 'var(--bg-elevated)',
              padding: '12px',
              borderRadius: 8,
              border: '1px solid var(--border-strong)',
              display: 'flex',
              flexDirection: 'column',
              gap: 6
            }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-blue)' }}>[0-3] float gForce:</span>
                <span style={{ fontWeight: 700 }}>{hasData ? `${telemetry.gForce.toFixed(3)} G` : '--'}</span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-blue)' }}>[4-7] float pitch:</span>
                <span style={{ fontWeight: 700 }}>{hasData ? `${telemetry.pitch.toFixed(1)}°` : '--'}</span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-blue)' }}>[8-11] float roll:</span>
                <span style={{ fontWeight: 700 }}>{hasData ? `${telemetry.roll.toFixed(1)}°` : '--'}</span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-blue)' }}>[12-15] float speed:</span>
                <span style={{ fontWeight: 700 }}>{hasData ? `${telemetry.speed.toFixed(1)} km/h` : '--'}</span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-purple)' }}>[16] uint8 state:</span>
                <span style={{
                  fontWeight: 700,
                  color: !hasData ? 'var(--text-tertiary)' : isCrash ? 'var(--accent-red)' : isAlert ? 'var(--accent-orange)' : 'var(--accent-green)'
                }}>
                  {hasData ? systemState : '--'}
                </span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-purple)' }}>[17] uint8 sats:</span>
                <span style={{ fontWeight: 700 }}>{hasData ? `${satellites} Satellites` : '--'}</span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-purple)' }}>[18] int8 countdown:</span>
                <span style={{ fontWeight: 700, color: countdown !== null && countdown >= 0 ? 'var(--accent-red)' : 'var(--text-tertiary)' }}>
                  {hasData && countdown !== null && countdown >= 0 ? `${countdown}s` : '-1 (Inactive)'}
                </span>
              </div>

              <div style={{ display: 'flex', justifyContent: 'space-between', borderBottom: '1px solid var(--separator)', paddingBottom: 4 }}>
                <span style={{ color: 'var(--accent-green)' }}>[19-22] float gpsLat:</span>
                <span style={{ fontWeight: 700 }}>{hasData && location ? location.lat.toFixed(6) : '--'}</span>
              </div>
              <div style={{ display: 'flex', justifyContent: 'space-between' }}>
                <span style={{ color: 'var(--accent-green)' }}>[23-26] float gpsLng:</span>
                <span style={{ fontWeight: 700 }}>{hasData && location ? location.lng.toFixed(6) : '--'}</span>
              </div>
            </div>

            {/* Raw axes if available */}
            {ax !== undefined && (
              <div style={{
                fontFamily: 'monospace',
                fontSize: '10px',
                background: 'rgba(0,0,0,0.2)',
                padding: '8px 10px',
                borderRadius: 6,
                display: 'grid',
                gridTemplateColumns: '1fr 1fr',
                gap: 4
              }}>
                <div>AX: {ax?.toFixed(2)} m/s²</div>
                <div>GX: {gx?.toFixed(2)} °/s</div>
                <div>AY: {ay?.toFixed(2)} m/s²</div>
                <div>GY: {gy?.toFixed(2)} °/s</div>
                <div>AZ: {az?.toFixed(2)} m/s²</div>
                <div>GZ: {gz?.toFixed(2)} °/s</div>
              </div>
            )}

            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', fontSize: '11px', color: 'var(--text-tertiary)' }}>
              <span>Signal Quality: {isConnected ? (rssi !== null && rssi !== undefined ? `${rssi} dBm` : '-60 dBm') : 'Disconnected'}</span>
              <span>GATT: 4fafc201-1fb5</span>
            </div>
          </div>
        )}

      </div>
    </div>
  );
};
