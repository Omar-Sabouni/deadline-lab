import {
  useCallback,
  useEffect,
  useId,
  useMemo,
  useRef,
  useState,
  type CSSProperties,
  type KeyboardEvent as ReactKeyboardEvent,
  type PointerEvent as ReactPointerEvent,
  type WheelEvent as ReactWheelEvent,
} from "react";

import "./Timeline.css";

export interface TimelineSlice {
  start: number;
  end: number;
  taskName: string;
  jobNumber?: number | null;
}

export interface TimelineEvent {
  time: number;
  type: string;
  taskName?: string | null;
  jobNumber?: number | null;
  detail?: string | null;
  deadline?: number | null;
}

export interface TimelineProps {
  slices: readonly TimelineSlice[];
  events?: readonly TimelineEvent[];
  horizon?: number;
  tasks?: readonly string[];
  selectedEvent?: TimelineEvent | null;
  onSelectEvent?: (event: TimelineEvent | null) => void;
  className?: string;
}

type Domain = { start: number; end: number };
type SelectedSlice = { index: number; slice: TimelineSlice } | null;
type EventKind =
  | "release"
  | "deadline"
  | "start"
  | "preempt"
  | "complete"
  | "miss"
  | "generic";

const VIEWBOX_WIDTH = 1_080;
const PLOT_LEFT = 132;
const PLOT_RIGHT = 28;
const PLOT_WIDTH = VIEWBOX_WIDTH - PLOT_LEFT - PLOT_RIGHT;
const TOP_GUTTER = 36;
const LANE_HEIGHT = 52;
const AXIS_HEIGHT = 54;
const MAX_VISUAL_ITEMS = 4_000;
const MAX_TABLE_ROWS = 500;
const TASK_COLORS = [
  "#0f766e",
  "#2563eb",
  "#7c3aed",
  "#b45309",
  "#be123c",
  "#0e7490",
  "#4d7c0f",
  "#6d5b4d",
];

const numberFormatter = new Intl.NumberFormat("en-US", {
  maximumFractionDigits: 3,
});

function formatTime(value: number): string {
  return numberFormatter.format(value);
}

function clamp(value: number, minimum: number, maximum: number): number {
  return Math.min(maximum, Math.max(minimum, value));
}

function eventKind(type: string): EventKind {
  const normalized = type.toLocaleLowerCase("en-US").replace(/[^a-z]/g, "");
  if (normalized.includes("miss") || normalized.includes("late")) return "miss";
  if (normalized.includes("deadline")) return "deadline";
  if (normalized.includes("release") || normalized.includes("arrival")) return "release";
  if (normalized.includes("preempt")) return "preempt";
  if (normalized.includes("complete") || normalized.includes("finish")) return "complete";
  if (
    normalized.includes("start") ||
    normalized.includes("dispatch") ||
    normalized.includes("resume")
  ) {
    return "start";
  }
  return "generic";
}

function describeJob(taskName?: string | null, jobNumber?: number | null): string {
  const task = taskName?.trim() || "scheduler";
  return jobNumber == null ? task : `${task}, job ${jobNumber}`;
}

function describeEvent(event: TimelineEvent): string {
  const detail = event.detail ? `. ${event.detail}` : "";
  const deadline =
    event.deadline == null ? "" : `. Deadline ${formatTime(event.deadline)}`;
  return `${event.type} at ${formatTime(event.time)} for ${describeJob(
    event.taskName,
    event.jobNumber,
  )}${deadline}${detail}`;
}

function describeSlice(slice: TimelineSlice): string {
  return `${describeJob(slice.taskName, slice.jobNumber)} ran from ${formatTime(
    slice.start,
  )} to ${formatTime(slice.end)} for ${formatTime(slice.end - slice.start)} time units`;
}

function evenlyLimit<T>(items: readonly T[], maximum: number): readonly T[] {
  if (maximum <= 0) return [];
  if (items.length <= maximum) return items;
  const result: T[] = [];
  const step = items.length / maximum;
  for (let index = 0; index < maximum; index += 1) {
    const item = items[Math.floor(index * step)];
    if (item !== undefined) result.push(item);
  }
  return result;
}

function makeTicks(domain: Domain, count = 7): number[] {
  const span = domain.end - domain.start;
  return Array.from({ length: count + 1 }, (_, index) => domain.start + (span * index) / count);
}

function EventGlyph({ kind, x, y }: { kind: EventKind; x: number; y: number }) {
  switch (kind) {
    case "release":
      return <circle cx={x} cy={y} r={6} />;
    case "deadline":
      return <path d={`M ${x} ${y - 8} L ${x + 7} ${y} L ${x} ${y + 8} L ${x - 7} ${y} Z`} />;
    case "start":
      return <path d={`M ${x - 6} ${y - 7} L ${x + 7} ${y} L ${x - 6} ${y + 7} Z`} />;
    case "preempt":
      return <path d={`M ${x - 7} ${y - 7} L ${x + 7} ${y + 7} M ${x + 7} ${y - 7} L ${x - 7} ${y + 7}`} />;
    case "complete":
      return <path d={`M ${x - 7} ${y} L ${x - 2} ${y + 6} L ${x + 8} ${y - 7}`} />;
    case "miss":
      return <path d={`M ${x} ${y - 9} L ${x + 8} ${y + 7} L ${x - 8} ${y + 7} Z M ${x} ${y - 3} L ${x} ${y + 2} M ${x} ${y + 5} L ${x} ${y + 5.2}`} />;
    default:
      return <rect x={x - 5} y={y - 5} width={10} height={10} rx={2} />;
  }
}

export function Timeline({
  slices,
  events = [],
  horizon,
  tasks = [],
  selectedEvent,
  onSelectEvent,
  className = "",
}: TimelineProps) {
  const validSlices = useMemo(
    () =>
      slices
        .map((slice, index) => ({ slice, index }))
        .filter(
          ({ slice }) =>
            Number.isFinite(slice.start) &&
            Number.isFinite(slice.end) &&
            slice.start >= 0 &&
            slice.end >= slice.start,
        ),
    [slices],
  );
  const validEvents = useMemo(
    () =>
      events
        .map((event, index) => ({ event, index }))
        .filter(({ event }) => Number.isFinite(event.time) && event.time >= 0),
    [events],
  );

  const fullHorizon = useMemo(() => {
    const sliceEnd = validSlices.reduce((maximum, item) => Math.max(maximum, item.slice.end), 0);
    const eventEnd = validEvents.reduce(
      (maximum, item) => Math.max(maximum, item.event.time),
      0,
    );
    return Math.max(1, Number.isFinite(horizon) ? (horizon ?? 0) : 0, sliceEnd, eventEnd);
  }, [horizon, validEvents, validSlices]);

  const taskNames = useMemo(() => {
    const ordered = new Set<string>();
    for (const task of tasks) if (task.trim()) ordered.add(task);
    for (const { slice } of validSlices) if (slice.taskName.trim()) ordered.add(slice.taskName);
    for (const { event } of validEvents) if (event.taskName?.trim()) ordered.add(event.taskName);
    return [...ordered];
  }, [tasks, validEvents, validSlices]);

  const laneNames = taskNames.length > 0 ? taskNames : ["No task data"];
  const laneIndex = useMemo(
    () => new Map(taskNames.map((taskName, index) => [taskName, index])),
    [taskNames],
  );
  const svgHeight = TOP_GUTTER + laneNames.length * LANE_HEIGHT + AXIS_HEIGHT;
  const [domain, setDomain] = useState<Domain>({ start: 0, end: fullHorizon });
  const [internalEventIndex, setInternalEventIndex] = useState<number | null>(null);
  const [selectedSlice, setSelectedSlice] = useState<SelectedSlice>(null);
  const [isDragging, setIsDragging] = useState(false);
  const dragState = useRef<{
    pointerId: number;
    clientX: number;
    domain: Domain;
  } | null>(null);
  const rawId = useId();
  const clipId = `timeline-clip-${rawId.replace(/[^a-zA-Z0-9_-]/g, "")}`;

  useEffect(() => {
    setDomain({ start: 0, end: fullHorizon });
    setInternalEventIndex(null);
    setSelectedSlice(null);
  }, [fullHorizon]);

  const currentEvent =
    selectedEvent === undefined
      ? internalEventIndex == null
        ? null
        : events[internalEventIndex] ?? null
      : selectedEvent;

  const xForTime = useCallback(
    (time: number) => PLOT_LEFT + ((time - domain.start) / (domain.end - domain.start)) * PLOT_WIDTH,
    [domain],
  );

  const resetView = useCallback(() => {
    setDomain({ start: 0, end: fullHorizon });
  }, [fullHorizon]);

  const zoom = useCallback(
    (factor: number, center = (domain.start + domain.end) / 2) => {
      const minimumSpan = Math.max(fullHorizon / 200, Number.EPSILON);
      const nextSpan = clamp((domain.end - domain.start) * factor, minimumSpan, fullHorizon);
      const relativeCenter = clamp(center, 0, fullHorizon);
      const nextStart = clamp(relativeCenter - nextSpan / 2, 0, fullHorizon - nextSpan);
      setDomain({ start: nextStart, end: nextStart + nextSpan });
    },
    [domain, fullHorizon],
  );

  const pan = useCallback(
    (amount: number) => {
      const span = domain.end - domain.start;
      const nextStart = clamp(domain.start + amount, 0, fullHorizon - span);
      setDomain({ start: nextStart, end: nextStart + span });
    },
    [domain, fullHorizon],
  );

  const clearSelection = useCallback(() => {
    setInternalEventIndex(null);
    setSelectedSlice(null);
    onSelectEvent?.(null);
  }, [onSelectEvent]);

  const handleChartKeyDown = (event: ReactKeyboardEvent<SVGSVGElement>) => {
    const panFraction = event.shiftKey ? 0.5 : 0.1;
    const span = domain.end - domain.start;
    switch (event.key) {
      case "ArrowLeft":
      case "PageUp":
        event.preventDefault();
        pan(-span * panFraction);
        break;
      case "ArrowRight":
      case "PageDown":
        event.preventDefault();
        pan(span * panFraction);
        break;
      case "+":
      case "=":
        event.preventDefault();
        zoom(0.7);
        break;
      case "-":
      case "_":
        event.preventDefault();
        zoom(1 / 0.7);
        break;
      case "0":
      case "Home":
        event.preventDefault();
        resetView();
        break;
      case "Escape":
        event.preventDefault();
        clearSelection();
        break;
      default:
        break;
    }
  };

  const handleWheel = (event: ReactWheelEvent<SVGSVGElement>) => {
    event.preventDefault();
    const bounds = event.currentTarget.getBoundingClientRect();
    const viewX = ((event.clientX - bounds.left) / bounds.width) * VIEWBOX_WIDTH;
    const plotFraction = clamp((viewX - PLOT_LEFT) / PLOT_WIDTH, 0, 1);
    const center = domain.start + plotFraction * (domain.end - domain.start);
    zoom(event.deltaY < 0 ? 0.8 : 1.25, center);
  };

  const handlePointerDown = (event: ReactPointerEvent<SVGSVGElement>) => {
    if (event.button !== 0) return;
    const target = event.target;
    if (
      target instanceof Element &&
      target.closest(".timeline__slice, .timeline__event")
    ) {
      return;
    }
    dragState.current = {
      pointerId: event.pointerId,
      clientX: event.clientX,
      domain,
    };
    event.currentTarget.setPointerCapture(event.pointerId);
    setIsDragging(true);
  };

  const handlePointerMove = (event: ReactPointerEvent<SVGSVGElement>) => {
    const drag = dragState.current;
    if (!drag || drag.pointerId !== event.pointerId) return;
    const bounds = event.currentTarget.getBoundingClientRect();
    const span = drag.domain.end - drag.domain.start;
    const timeDelta = -((event.clientX - drag.clientX) / bounds.width) *
      (VIEWBOX_WIDTH / PLOT_WIDTH) *
      span;
    const nextStart = clamp(drag.domain.start + timeDelta, 0, fullHorizon - span);
    setDomain({ start: nextStart, end: nextStart + span });
  };

  const handlePointerEnd = (event: ReactPointerEvent<SVGSVGElement>) => {
    if (dragState.current?.pointerId !== event.pointerId) return;
    dragState.current = null;
    if (event.currentTarget.hasPointerCapture(event.pointerId)) {
      event.currentTarget.releasePointerCapture(event.pointerId);
    }
    setIsDragging(false);
  };

  const visibleSlices = useMemo(
    () =>
      validSlices.filter(
        ({ slice }) => slice.end >= domain.start && slice.start <= domain.end,
      ),
    [domain, validSlices],
  );
  const visibleEvents = useMemo(
    () =>
      validEvents.filter(
        ({ event }) => event.time >= domain.start && event.time <= domain.end,
      ),
    [domain, validEvents],
  );
  const visualBudgets = useMemo(() => {
    const total = visibleSlices.length + visibleEvents.length;
    if (total <= MAX_VISUAL_ITEMS) {
      return { slices: visibleSlices.length, events: visibleEvents.length };
    }
    if (visibleSlices.length === 0) return { slices: 0, events: MAX_VISUAL_ITEMS };
    if (visibleEvents.length === 0) return { slices: MAX_VISUAL_ITEMS, events: 0 };
    const sliceBudget = clamp(
      Math.floor((MAX_VISUAL_ITEMS * visibleSlices.length) / total),
      1,
      MAX_VISUAL_ITEMS - 1,
    );
    return { slices: sliceBudget, events: MAX_VISUAL_ITEMS - sliceBudget };
  }, [visibleEvents.length, visibleSlices.length]);
  const drawnSlices = useMemo(
    () => evenlyLimit(visibleSlices, visualBudgets.slices),
    [visibleSlices, visualBudgets.slices],
  );
  const drawnEvents = useMemo(() => {
    if (visibleEvents.length <= visualBudgets.events) return visibleEvents;
    const important = visibleEvents.filter(({ event }) => {
      const kind = eventKind(event.type);
      return kind === "miss" || kind === "deadline";
    });
    const retainedImportant = evenlyLimit(important, visualBudgets.events);
    const available = Math.max(0, visualBudgets.events - retainedImportant.length);
    const sampled = evenlyLimit(
      visibleEvents.filter(({ event }) => {
        const kind = eventKind(event.type);
        return kind !== "miss" && kind !== "deadline";
      }),
      available,
    );
    return [...retainedImportant, ...sampled].sort((left, right) => left.event.time - right.event.time);
  }, [visibleEvents, visualBudgets.events]);
  const isVisuallyLimited =
    drawnSlices.length < visibleSlices.length || drawnEvents.length < visibleEvents.length;
  const ticks = useMemo(() => makeTicks(domain), [domain]);

  const selectEvent = (event: TimelineEvent, originalIndex: number) => {
    setInternalEventIndex(originalIndex);
    setSelectedSlice(null);
    onSelectEvent?.(event);
  };

  const selectSlice = (slice: TimelineSlice, originalIndex: number) => {
    setSelectedSlice({ slice, index: originalIndex });
    setInternalEventIndex(null);
    onSelectEvent?.(null);
  };

  const activateOnKeyboard = (
    event: ReactKeyboardEvent<SVGGElement>,
    activate: () => void,
  ) => {
    if (event.key === "Enter" || event.key === " ") {
      event.preventDefault();
      event.stopPropagation();
      activate();
    }
  };

  const visibleTableRows = useMemo(() => {
    const rows: Array<
      | { kind: "Execution"; time: number; end: number; item: TimelineSlice }
      | { kind: "Event"; time: number; end: null; item: TimelineEvent }
    > = [
      ...visibleSlices.map(({ slice }) => ({
        kind: "Execution" as const,
        time: slice.start,
        end: slice.end,
        item: slice,
      })),
      ...visibleEvents.map(({ event }) => ({
        kind: "Event" as const,
        time: event.time,
        end: null,
        item: event,
      })),
    ];
    rows.sort((left, right) => left.time - right.time || (left.end ?? left.time) - (right.end ?? right.time));
    return rows.slice(0, MAX_TABLE_ROWS);
  }, [visibleEvents, visibleSlices]);

  return (
    <section
      className={`timeline ${className}`.trim()}
      aria-labelledby={`${clipId}-heading`}
      data-testid="timeline"
    >
      <div className="timeline__header">
        <div>
          <p className="timeline__eyebrow">Bounded simulation</p>
          <h2 id={`${clipId}-heading`}>Execution timeline</h2>
          <p className="timeline__range" aria-live="polite">
            Viewing {formatTime(domain.start)}–{formatTime(domain.end)} of {formatTime(fullHorizon)}
          </p>
        </div>
        <div className="timeline__controls" role="group" aria-label="Timeline view controls">
          <button type="button" onClick={() => pan(-(domain.end - domain.start) * 0.2)} aria-label="Pan timeline left">
            ←
          </button>
          <button type="button" onClick={() => pan((domain.end - domain.start) * 0.2)} aria-label="Pan timeline right">
            →
          </button>
          <button type="button" onClick={() => zoom(0.7)} aria-label="Zoom timeline in">
            +
          </button>
          <button type="button" onClick={() => zoom(1 / 0.7)} aria-label="Zoom timeline out">
            −
          </button>
          <button type="button" className="timeline__reset" onClick={resetView}>
            Reset view
          </button>
        </div>
      </div>

      <p className="timeline__instructions" id={`${clipId}-instructions`}>
        Drag or use the arrow keys to pan. Use plus and minus to zoom, Home to reset, and Escape to clear the inspector.
      </p>

      <div className="timeline__canvas-wrap">
        <svg
          className={`timeline__canvas${isDragging ? " timeline__canvas--dragging" : ""}`}
          viewBox={`0 0 ${VIEWBOX_WIDTH} ${svgHeight}`}
          role="group"
          aria-label="Execution timeline"
          aria-describedby={`${clipId}-instructions`}
          tabIndex={0}
          onKeyDown={handleChartKeyDown}
          onWheel={handleWheel}
          onPointerDown={handlePointerDown}
          onPointerMove={handlePointerMove}
          onPointerUp={handlePointerEnd}
          onPointerCancel={handlePointerEnd}
        >
          <defs>
            <clipPath id={clipId}>
              <rect
                x={PLOT_LEFT}
                y={TOP_GUTTER - 12}
                width={PLOT_WIDTH}
                height={laneNames.length * LANE_HEIGHT + 20}
              />
            </clipPath>
            <pattern id={`${clipId}-miss-pattern`} width="8" height="8" patternUnits="userSpaceOnUse" patternTransform="rotate(45)">
              <line x1="0" y1="0" x2="0" y2="8" className="timeline__miss-pattern-line" />
            </pattern>
          </defs>

          <rect className="timeline__plot-background" x={PLOT_LEFT} y={TOP_GUTTER - 12} width={PLOT_WIDTH} height={laneNames.length * LANE_HEIGHT} />

          {ticks.map((tick) => {
            const x = xForTime(tick);
            return (
              <g key={tick} aria-hidden="true">
                <line className="timeline__gridline" x1={x} y1={TOP_GUTTER - 12} x2={x} y2={TOP_GUTTER + laneNames.length * LANE_HEIGHT} />
                <text className="timeline__tick-label" x={x} y={TOP_GUTTER + laneNames.length * LANE_HEIGHT + 28} textAnchor="middle">
                  {formatTime(tick)}
                </text>
              </g>
            );
          })}

          {laneNames.map((taskName, index) => {
            const y = TOP_GUTTER + index * LANE_HEIGHT;
            return (
              <g key={taskName} aria-hidden="true">
                <text className="timeline__lane-label" x={PLOT_LEFT - 12} y={y + 23} textAnchor="end">
                  {taskName}
                </text>
                <line className="timeline__lane-line" x1={PLOT_LEFT} y1={y + LANE_HEIGHT - 5} x2={PLOT_LEFT + PLOT_WIDTH} y2={y + LANE_HEIGHT - 5} />
              </g>
            );
          })}

          <g clipPath={`url(#${clipId})`}>
            {drawnSlices.map(({ slice, index }) => {
              const lane = laneIndex.get(slice.taskName);
              if (lane == null) return null;
              const x = xForTime(Math.max(slice.start, domain.start));
              const endX = xForTime(Math.min(slice.end, domain.end));
              const width = Math.max(1.5, endX - x);
              const y = TOP_GUTTER + lane * LANE_HEIGHT + 8;
              const isSelected = selectedSlice?.index === index;
              const style = { "--timeline-task-color": TASK_COLORS[lane % TASK_COLORS.length] } as CSSProperties;
              const activate = () => selectSlice(slice, index);
              return (
                <g
                  className={`timeline__slice${isSelected ? " timeline__slice--selected" : ""}`}
                  key={`slice-${index}`}
                  role="button"
                  tabIndex={0}
                  aria-label={describeSlice(slice)}
                  style={style}
                  onClick={(event) => {
                    event.stopPropagation();
                    activate();
                  }}
                  onKeyDown={(event) => activateOnKeyboard(event, activate)}
                >
                  <title>{describeSlice(slice)}</title>
                  <rect x={x} y={y} width={width} height={28} rx={4} />
                  {width > 58 ? (
                    <text x={x + 7} y={y + 19} aria-hidden="true">
                      {slice.jobNumber == null ? slice.taskName : `J${slice.jobNumber}`}
                    </text>
                  ) : null}
                </g>
              );
            })}

            {drawnEvents.map(({ event, index }) => {
              const x = xForTime(event.time);
              const lane = event.taskName ? laneIndex.get(event.taskName) : undefined;
              const y = lane == null ? TOP_GUTTER - 2 : TOP_GUTTER + lane * LANE_HEIGHT + 22;
              const kind = eventKind(event.type);
              const isSelected = currentEvent === event;
              const activate = () => selectEvent(event, index);
              return (
                <g
                  key={`event-${index}`}
                >
                  <line
                    className={`timeline__event-stem timeline__event-stem--${kind}`}
                    x1={x}
                    y1={TOP_GUTTER - 9}
                    x2={x}
                    y2={TOP_GUTTER + laneNames.length * LANE_HEIGHT - 6}
                    aria-hidden="true"
                  />
                  <g
                    className={`timeline__event timeline__event--${kind}${isSelected ? " timeline__event--selected" : ""}`}
                    role="button"
                    tabIndex={0}
                    aria-label={describeEvent(event)}
                    onClick={(pointerEvent) => {
                      pointerEvent.stopPropagation();
                      activate();
                    }}
                    onKeyDown={(keyEvent) => activateOnKeyboard(keyEvent, activate)}
                  >
                    <title>{describeEvent(event)}</title>
                    <circle className="timeline__event-hit" cx={x} cy={y} r={12} />
                    <EventGlyph kind={kind} x={x} y={y} />
                  </g>
                </g>
              );
            })}
          </g>

          <text className="timeline__axis-label" x={PLOT_LEFT + PLOT_WIDTH} y={svgHeight - 7} textAnchor="end" aria-hidden="true">
            Time units
          </text>
        </svg>
      </div>

      {isVisuallyLimited ? (
        <p className="timeline__notice" role="status">
          This view contains more than {MAX_VISUAL_ITEMS.toLocaleString("en-US")} marks. Representative marks are shown; zoom in to inspect every nearby transition. Deadline and miss markers are prioritized.
        </p>
      ) : null}

      <div className="timeline__below">
        <aside className="timeline__inspector" aria-live="polite" aria-label="Timeline event inspector">
          <div className="timeline__inspector-heading">
            <h3>Inspector</h3>
            {currentEvent || selectedSlice ? (
              <button type="button" onClick={clearSelection} aria-label="Clear timeline selection">
                Clear
              </button>
            ) : null}
          </div>
          {currentEvent ? (
            <dl>
              <div><dt>Event</dt><dd>{currentEvent.type}</dd></div>
              <div><dt>Time</dt><dd>{formatTime(currentEvent.time)}</dd></div>
              <div><dt>Task</dt><dd>{currentEvent.taskName || "Scheduler"}</dd></div>
              {currentEvent.jobNumber != null ? <div><dt>Job</dt><dd>{currentEvent.jobNumber}</dd></div> : null}
              {currentEvent.deadline != null ? <div><dt>Deadline</dt><dd>{formatTime(currentEvent.deadline)}</dd></div> : null}
              {currentEvent.detail ? <div className="timeline__inspector-detail"><dt>Detail</dt><dd>{currentEvent.detail}</dd></div> : null}
            </dl>
          ) : selectedSlice ? (
            <dl>
              <div><dt>Execution</dt><dd>{selectedSlice.slice.taskName}</dd></div>
              {selectedSlice.slice.jobNumber != null ? <div><dt>Job</dt><dd>{selectedSlice.slice.jobNumber}</dd></div> : null}
              <div><dt>Start</dt><dd>{formatTime(selectedSlice.slice.start)}</dd></div>
              <div><dt>End</dt><dd>{formatTime(selectedSlice.slice.end)}</dd></div>
              <div><dt>Duration</dt><dd>{formatTime(selectedSlice.slice.end - selectedSlice.slice.start)}</dd></div>
            </dl>
          ) : (
            <p>Select an execution block or event marker to inspect its timing.</p>
          )}
        </aside>

        <div className="timeline__legend" role="group" aria-label="Timeline legend">
          <h3>Event marks</h3>
          <ul>
            <li><span className="timeline__legend-mark timeline__legend-mark--release" aria-hidden="true">●</span>Release</li>
            <li><span className="timeline__legend-mark timeline__legend-mark--deadline" aria-hidden="true">◆</span>Deadline</li>
            <li><span className="timeline__legend-mark timeline__legend-mark--preempt" aria-hidden="true">×</span>Preemption</li>
            <li><span className="timeline__legend-mark timeline__legend-mark--complete" aria-hidden="true">✓</span>Completion</li>
            <li><span className="timeline__legend-mark timeline__legend-mark--miss" aria-hidden="true">△</span>Miss</li>
          </ul>
        </div>
      </div>

      <details className="timeline__table-wrap" open>
        <summary>Timeline events ({visibleSlices.length + visibleEvents.length} in view)</summary>
        <div
          className="timeline__table-scroll"
          role="region"
          aria-label="Scrollable timeline event records"
          tabIndex={0}
        >
          <table>
            <caption>Timeline events</caption>
            <thead>
              <tr>
                <th scope="col">Kind</th>
                <th scope="col">Time</th>
                <th scope="col">End</th>
                <th scope="col">Task</th>
                <th scope="col">Job</th>
                <th scope="col">Detail</th>
              </tr>
            </thead>
            <tbody>
              {visibleTableRows.length === 0 ? (
                <tr><td colSpan={6}>No execution or event records in this view.</td></tr>
              ) : (
                visibleTableRows.map((row, index) => {
                  if (row.kind === "Execution") {
                    return (
                      <tr key={`table-slice-${index}`}>
                        <td>Execution</td>
                        <td>{formatTime(row.item.start)}</td>
                        <td>{formatTime(row.item.end)}</td>
                        <td>{row.item.taskName}</td>
                        <td>{row.item.jobNumber ?? "—"}</td>
                        <td>{formatTime(row.item.end - row.item.start)} time units</td>
                      </tr>
                    );
                  }
                  return (
                    <tr key={`table-event-${index}`}>
                      <td>{row.item.type}</td>
                      <td>{formatTime(row.item.time)}</td>
                      <td>—</td>
                      <td>{row.item.taskName || "Scheduler"}</td>
                      <td>{row.item.jobNumber ?? "—"}</td>
                      <td>{row.item.detail || (row.item.deadline == null ? "—" : `Deadline ${formatTime(row.item.deadline)}`)}</td>
                    </tr>
                  );
                })
              )}
            </tbody>
          </table>
        </div>
        {visibleTableRows.length < visibleSlices.length + visibleEvents.length ? (
          <p className="timeline__table-note">Showing the first {MAX_TABLE_ROWS} chronologically sorted rows in the current view. Zoom in to narrow the table.</p>
        ) : null}
      </details>
    </section>
  );
}

export default Timeline;
