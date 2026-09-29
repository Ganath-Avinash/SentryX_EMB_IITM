import React, { useEffect, useRef } from 'react';
import { AlertOctagon, CheckCircle } from 'lucide-react';

interface EmergencyHUDProps {
  countdown: number | null;
  sosDuration: number;        // 10 | 30 | 60 — drives SVG ring math
  onCancel: () => void;
  isConfirmed: boolean;
  isSent: boolean;
  contacts?: { name: string; phone: string }[];
  location?: { lat: number; lng: number };
}

export const EmergencyHUD: React.FC<EmergencyHUDProps> = ({
  countdown,
  sosDuration,
  onCancel,
  isSent,
  contacts = [],
  location = { lat: 13.0827, lng: 80.2707 },
}) => {
  const audioRef = useRef<HTMLAudioElement | null>(null);
  void audioRef;

  useEffect(() => {
    // Generate emergency sound alert using Web Audio API
    try {
      const AudioContextClass = window.AudioContext || (window as unknown as { webkitAudioContext: typeof AudioContext }).webkitAudioContext;
      const audioCtx = new AudioContextClass();
      let isPlaying = true;

      const playBeep = () => {
        if (!isPlaying || isSent) return;
        const oscillator = audioCtx.createOscillator();
        const gainNode = audioCtx.createGain();

        oscillator.type = 'square';
        oscillator.frequency.setValueAtTime(850, audioCtx.currentTime);
        oscillator.frequency.exponentialRampToValueAtTime(450, audioCtx.currentTime + 0.25);

        gainNode.gain.setValueAtTime(0.35, audioCtx.currentTime);
        gainNode.gain.exponentialRampToValueAtTime(0.01, audioCtx.currentTime + 0.25);

        oscillator.connect(gainNode);
        gainNode.connect(audioCtx.destination);

        oscillator.start();
        oscillator.stop(audioCtx.currentTime + 0.25);

        setTimeout(playBeep, 600);
      };

      if (!isSent) {
        playBeep();
      }

      return () => {
        isPlaying = false;
        audioCtx.close().catch(() => {});
      };
    } catch {
      // Audio context might be restricted before user interaction
    }
  }, [isSent]);

  if (isSent) {
    const mapsUrl = `https://maps.google.com/?q=${location.lat.toFixed(6)},${location.lng.toFixed(6)}`;
    return (
      <div className="emergency-fullscreen-overlay emergency-fullscreen-overlay--sent" style={{ padding: '24px 20px', overflowY: 'auto' }}>
        <div style={{
          width: '72px',
          height: '72px',
          borderRadius: '50%',
          background: 'rgba(5, 150, 105, 0.15)',
          border: '2px solid var(--accent-green)',
          display: 'flex',
          alignItems: 'center',
          justifyContent: 'center',
          marginBottom: '16px'
        }}>
          <CheckCircle size={38} color="var(--accent-green)" />
        </div>

        <h1 style={{ fontSize: '24px', fontWeight: 800, letterSpacing: '-0.02em', marginBottom: '6px', textAlign: 'center' }}>
          Emergency SOS Dispatched
        </h1>
        <p style={{ color: 'var(--text-secondary)', fontSize: '13px', lineHeight: 1.5, maxWidth: '340px', marginBottom: '20px', textAlign: 'center' }}>
          30-second window expired without cancellation. Live GPS coordinates and emergency dispatch have been sent to:
        </p>

        {/* Recipients List */}
        <div style={{ width: '100%', maxWidth: '360px', display: 'flex', flexDirection: 'column', gap: '8px', marginBottom: '20px' }}>
          {/* Priority 108 Emergency Ambulance */}
          <div style={{
            background: 'rgba(239, 68, 68, 0.1)',
            border: '1px solid rgba(239, 68, 68, 0.4)',
            borderRadius: '10px',
            padding: '10px 14px',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'space-between'
          }}>
            <div>
              <div style={{ fontWeight: 700, fontSize: '13px', color: '#ff4d4f' }}>
                🚑 National Emergency Ambulance
              </div>
              <div style={{ fontSize: '12px', color: 'var(--text-secondary)' }}>Dial 108 Dispatch Center</div>
            </div>
            <span style={{ fontSize: '11px', fontWeight: 700, color: 'var(--accent-green)', background: 'rgba(16, 185, 129, 0.15)', padding: '3px 8px', borderRadius: '6px' }}>
              DISPATCHED
            </span>
          </div>

          {/* User Contacts */}
          {contacts.map((c, i) => (
            <div key={i} style={{
              background: 'var(--bg-secondary)',
              border: '1px solid var(--border)',
              borderRadius: '10px',
              padding: '10px 14px',
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'space-between'
            }}>
              <div>
                <div style={{ fontWeight: 700, fontSize: '13px' }}>{c.name}</div>
                <div style={{ fontSize: '12px', color: 'var(--text-secondary)' }}>{c.phone}</div>
              </div>
              <span style={{ fontSize: '11px', fontWeight: 700, color: 'var(--accent-green)', background: 'rgba(16, 185, 129, 0.15)', padding: '3px 8px', borderRadius: '6px' }}>
                DISPATCHED
              </span>
            </div>
          ))}
        </div>

        {/* GPS Location Pin */}
        <div style={{
          width: '100%',
          maxWidth: '360px',
          background: 'var(--bg-tertiary)',
          border: '1px solid var(--border)',
          borderRadius: '10px',
          padding: '12px 14px',
          marginBottom: '24px',
          fontSize: '12px'
        }}>
          <div style={{ color: 'var(--text-tertiary)', fontWeight: 600, marginBottom: 4 }}>CRASH COORDINATES BROADCASTED:</div>
          <a
            href={mapsUrl}
            target="_blank"
            rel="noopener noreferrer"
            style={{ color: 'var(--accent-blue)', textDecoration: 'underline', fontWeight: 700, display: 'block', wordBreak: 'break-all' }}
          >
            {location.lat.toFixed(6)}, {location.lng.toFixed(6)} (Open Google Maps)
          </a>
        </div>

        <button
          id="btn-return-dashboard"
          className="btn btn-primary"
          style={{ width: '100%', maxWidth: '360px', padding: '14px', fontWeight: 700 }}
          onClick={onCancel}
        >
          Return to Dashboard
        </button>
      </div>
    );
  }

  // Use sosDuration as the ring denominator — supports 10s / 30s / 60s
  const safeCountdown = countdown ?? sosDuration;
  const radius = 80;
  const circumference = 2 * Math.PI * radius;
  const strokeDashoffset = circumference * (1 - safeCountdown / sosDuration);

  return (
    <div className="emergency-fullscreen-overlay">
      {/* Top Header */}
      <div>
        <div className="emergency-header-badge">
          <AlertOctagon size={16} color="#ffffff" />
          <span>Impact Detected</span>
        </div>

        <h1 className="emergency-title">
          CRASH DETECTED
        </h1>

        <p className="emergency-subtitle">
          Emergency SOS will trigger automatically in
        </p>
      </div>

      {/* Big Circular Countdown */}
      <div className="emergency-timer-wrap">
        <svg style={{ position: 'absolute', inset: 0, width: '100%', height: '100%', transform: 'rotate(-90deg)' }}>
          <circle
            cx="95"
            cy="95"
            r={radius}
            stroke="rgba(255, 255, 255, 0.25)"
            strokeWidth="10"
            fill="none"
          />
          <circle
            cx="95"
            cy="95"
            r={radius}
            stroke="#ffffff"
            strokeWidth="10"
            strokeLinecap="round"
            fill="none"
            strokeDasharray={circumference}
            strokeDashoffset={strokeDashoffset}
            style={{ transition: 'stroke-dashoffset 1s linear' }}
          />
        </svg>
        <div className="emergency-timer-num">
          {safeCountdown}
        </div>
      </div>

      {/* Sole prominent action button */}
      <div style={{ width: '100%' }}>
        <button
          id="btn-cancel-emergency"
          className="emergency-btn-ok"
          onClick={onCancel}
        >
          I'M OK — CANCEL SOS
        </button>
        <p style={{ fontSize: '11px', opacity: 0.85, marginTop: '12px' }}>
          Tap button above if you do not require emergency assistance
        </p>
      </div>
    </div>
  );
};
