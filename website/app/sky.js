// The twilight sky behind every page: aurora ribbons, stars and drifting clouds.
const stars = Array.from({ length: 90 }, (_, i) => ({
  left: `${(i * 61.8) % 100}%`,
  top: `${(i * 37.3) % 70}%`,
  size: i % 9 === 0 ? 3 : i % 3 === 0 ? 2 : 1,
  delay: `${(i % 11) * 0.45}s`,
}));

const wave = 'M0 90 C180 30 360 140 560 90 S940 20 1160 80 S1380 130 1440 70 V200 H0 Z';

export default function Sky() {
  return (
    <div className="sky" aria-hidden="true">
      <div className="ribbon one" />
      <div className="ribbon two" />
      <div className="ribbon three" />
      {stars.map((s, i) => (
        <i key={i} className="star" style={{ left: s.left, top: s.top, width: s.size, height: s.size, animationDelay: s.delay }} />
      ))}
      {['back', 'middle', 'front'].map((layer) => (
        <div key={layer} className={`cloud ${layer}`}>
          {[0, 1].map((n) => (
            <svg key={n} viewBox="0 0 1440 200" preserveAspectRatio="none"><path d={wave} /></svg>
          ))}
        </div>
      ))}
    </div>
  );
}
