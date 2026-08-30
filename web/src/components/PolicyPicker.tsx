import { POLICY_META, type StudioPolicy } from "../model";

interface PolicyPickerProps {
  value: StudioPolicy;
  disabled?: boolean;
  fpAvailable: boolean;
  onChange: (policy: StudioPolicy) => void;
}

const policies: StudioPolicy[] = ["rm", "edf", "fp", "fcfs"];

export function PolicyPicker({ value, disabled = false, fpAvailable, onChange }: PolicyPickerProps) {
  return (
    <div className="policy-picker">
      <label className="field-label" htmlFor="policy-select">Scheduling policy</label>
      <select
        id="policy-select"
        data-testid="policy-select"
        className="mobile-policy-select"
        value={value}
        disabled={disabled}
        onChange={(event) => onChange(event.currentTarget.value as StudioPolicy)}
      >
        {policies.map((policy) => (
          <option key={policy} value={policy} disabled={policy === "fp" && !fpAvailable}>
            {POLICY_META[policy].label}
          </option>
        ))}
      </select>
      <div className="segmented policy-segments" role="group" aria-label="Scheduling policy">
        {policies.map((policy) => {
          const unavailable = policy === "fp" && !fpAvailable;
          return (
            <button
              key={policy}
              type="button"
              className={value === policy ? "selected" : ""}
              aria-pressed={value === policy}
              disabled={disabled || unavailable}
              title={unavailable ? "Every task needs a unique fixed priority." : POLICY_META[policy].description}
              onClick={() => onChange(policy)}
            >
              <strong>{POLICY_META[policy].short}</strong>
              <span>{policy === "fcfs" ? "Non-preemptive" : POLICY_META[policy].label.replace(POLICY_META[policy].short, "")}</span>
            </button>
          );
        })}
      </div>
      <p className="field-help">{POLICY_META[value].description}</p>
      {!fpAvailable && (
        <p className="field-help warning-text">FP requires a unique positive priority for every task.</p>
      )}
    </div>
  );
}

