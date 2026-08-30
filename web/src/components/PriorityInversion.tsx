interface PriorityInversionProps {
  withoutInheritance?: number;
  withInheritance?: number;
}

export function PriorityInversion({ withoutInheritance = 7, withInheritance = 3 }: PriorityInversionProps) {
  const maximum = Math.max(withoutInheritance, withInheritance, 1);
  const reduction = withoutInheritance > 0
    ? Math.round(((withoutInheritance - withInheritance) / withoutInheritance) * 100)
    : 0;
  return (
    <section className="panel inversion-panel" aria-labelledby="inversion-heading">
      <div className="inversion-copy">
        <p className="eyebrow">Concurrency case study</p>
        <h2 id="inversion-heading">Priority inheritance shortens high-priority blocking.</h2>
        <p>
          A low-priority task owns a shared resource. Without inheritance, a medium-priority task can delay
          the lock holder—and indirectly block the highest-priority task.
        </p>
        <span className="synthetic-label">Synthetic deterministic scenario</span>
      </div>
      <div className="inversion-visual" role="img" aria-label={`High-priority blocking falls from ${withoutInheritance} to ${withInheritance} time units with priority inheritance`}>
        <div className="blocking-row">
          <div className="blocking-label"><span>Without inheritance</span><strong>{withoutInheritance} units</strong></div>
          <div className="blocking-track"><span className="blocking-bar without" style={{ width: `${(withoutInheritance / maximum) * 100}%` }} /></div>
        </div>
        <div className="blocking-row">
          <div className="blocking-label"><span>With inheritance</span><strong>{withInheritance} units</strong></div>
          <div className="blocking-track"><span className="blocking-bar with" style={{ width: `${(withInheritance / maximum) * 100}%` }} /></div>
        </div>
        <div className="reduction-callout"><strong>{reduction}%</strong><span>less blocking in this modeled trace</span></div>
      </div>
    </section>
  );
}

