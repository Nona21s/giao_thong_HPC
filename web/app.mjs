import { SimulationEngine } from "./simulation.mjs";
import { PlanWorkerPool } from "./worker-pool.mjs";

const controls = {
  scenario: document.querySelector("#scenario"),
  steps: document.querySelector("#steps"),
  gridSize: document.querySelector("#grid-size"),
  maxSpeed: document.querySelector("#max-speed"),
  slowdown: document.querySelector("#slowdown"),
  arrivalRate: document.querySelector("#arrival-rate"),
  initialDensity: document.querySelector("#initial-density"),
  seed: document.querySelector("#seed"),
  northSouthGreen: document.querySelector("#north-south-green"),
  eastWestGreen: document.querySelector("#east-west-green"),
  parallelMode: document.querySelector("#parallel-mode"),
  threadCount: document.querySelector("#thread-count"),
};

const canvas = document.querySelector("#simulation");
const context = canvas.getContext("2d");
const runButton = document.querySelector("#run");
const stepButton = document.querySelector("#step");
const resetButton = document.querySelector("#reset");
const statusMessage = document.querySelector("#message");

let scenarios = [];
let engine = null;
let workerPool = null;
let dirty = false;
let timer = null;
let stepping = false;

function setFormValue(control, value) {
  control.value = String(value);
}

function applyScenario() {
  const scenario = scenarios[Number(controls.scenario.value)];
  if (!scenario) {
    return;
  }
  setFormValue(controls.steps, scenario.steps);
  setFormValue(controls.gridSize, scenario.grid_size);
  setFormValue(controls.maxSpeed, scenario.max_speed);
  setFormValue(controls.slowdown, scenario.random_slowdown_probability);
  setFormValue(controls.arrivalRate, scenario.arrival_rate);
  setFormValue(controls.initialDensity, scenario.initial_density);
  setFormValue(controls.seed, scenario.seed);
  setFormValue(controls.northSouthGreen, scenario.north_south_green_ticks);
  setFormValue(controls.eastWestGreen, scenario.east_west_green_ticks);
  resetSimulation();
}

function selectedConfig() {
  const numeric = (control) => {
    const value = control.valueAsNumber;
    if (!Number.isFinite(value)) {
      throw new RangeError("Vui lòng nhập đầy đủ các tham số số.");
    }
    return value;
  };
  const seedText = controls.seed.value.trim();
  if (!/^\d{1,20}$/.test(seedText)) {
    throw new RangeError("Hạt giống phải là số nguyên không âm, tối đa 20 chữ số.");
  }

  return {
    steps: numeric(controls.steps),
    grid_size: numeric(controls.gridSize),
    max_speed: numeric(controls.maxSpeed),
    random_slowdown_probability: numeric(controls.slowdown),
    arrival_rate: numeric(controls.arrivalRate),
    initial_density: numeric(controls.initialDensity),
    seed: BigInt(seedText),
    north_south_green_ticks: numeric(controls.northSouthGreen),
    east_west_green_ticks: numeric(controls.eastWestGreen),
  };
}

function resetSimulation() {
  stopRunning();
  terminateWorkerPool();
  try {
    engine = new SimulationEngine(selectedConfig());
    dirty = false;
    statusMessage.textContent = "";
    refresh();
    return true;
  } catch (error) {
    engine = null;
    dirty = true;
    statusMessage.textContent = error.message;
    runButton.textContent = "Chạy";
    return false;
  }
}

function stopRunning() {
  if (timer !== null) {
    window.clearInterval(timer);
    timer = null;
  }
  runButton.textContent = "Chạy";
}

function terminateWorkerPool() {
  if (workerPool !== null) {
    workerPool.terminate();
    workerPool = null;
  }
}

function getWorkerPool() {
  const threadCount = controls.threadCount.valueAsNumber;
  if (!Number.isInteger(threadCount) || threadCount < 1 || threadCount > 64) {
    throw new RangeError("Số luồng trình duyệt phải nằm trong khoảng 1–64.");
  }
  if (workerPool === null || workerPool.threadCount !== threadCount) {
    terminateWorkerPool();
    workerPool = new PlanWorkerPool(engine.routes, threadCount);
  }
  return workerPool;
}

function markDirty() {
  dirty = true;
  stopRunning();
  statusMessage.textContent = "Tham số đã đổi — nhấn Chạy hoặc Bước tiếp để áp dụng.";
}

function ensureEngine() {
  if (dirty || engine === null) {
    return resetSimulation();
  }
  return true;
}

async function advanceOnce() {
  if (stepping) {
    return;
  }
  if (!ensureEngine()) {
    return;
  }
  if (engine.tick >= BigInt(engine.config.steps)) {
    stopRunning();
    return;
  }
  stepping = true;
  try {
    if (controls.parallelMode.checked) {
      await engine.stepParallel(getWorkerPool());
    } else {
      terminateWorkerPool();
      engine.step();
    }
    refresh();
  } catch (error) {
    stopRunning();
    terminateWorkerPool();
    statusMessage.textContent = error.message;
  } finally {
    stepping = false;
  }
  if (engine.tick >= BigInt(engine.config.steps)) {
    stopRunning();
    terminateWorkerPool();
    statusMessage.textContent = "Mô phỏng đã hoàn tất.";
  }
}

function toggleRunning() {
  if (timer !== null) {
    stopRunning();
    return;
  }
  if (!ensureEngine()) {
    return;
  }
  if (engine.tick >= BigInt(engine.config.steps)) {
    statusMessage.textContent = "Đã chạy hết số bước. Nhấn Đặt lại để chạy lại.";
    return;
  }
  timer = window.setInterval(advanceOnce, 100);
  runButton.textContent = "Tạm dừng";
}

function resizeCanvas() {
  const ratio = window.devicePixelRatio || 1;
  const bounds = canvas.getBoundingClientRect();
  canvas.width = Math.max(1, Math.round(bounds.width * ratio));
  canvas.height = Math.max(1, Math.round(bounds.height * ratio));
  context.setTransform(ratio, 0, 0, ratio, 0, 0);
  draw();
}

function draw() {
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  context.fillStyle = "#e9eee5";
  context.fillRect(0, 0, width, height);
  if (engine === null) {
    return;
  }

  const size = engine.size;
  const scale = Math.min((width - 72) / size, (height - 72) / size);
  const worldSize = size * scale;
  const left = (width - worldSize) / 2;
  const top = (height - worldSize) / 2;
  const centerX = left + worldSize / 2;
  const centerY = top + worldSize / 2;
  const laneSpacing = scale * 4;
  const roadWidth = scale * 16;
  const halfRoad = roadWidth / 2;

  context.fillStyle = "#41464c";
  context.fillRect(centerX - halfRoad, top, roadWidth, worldSize);
  context.fillRect(left, centerY - halfRoad, worldSize, roadWidth);

  context.strokeStyle = "#ebe1aa";
  context.lineWidth = Math.max(1, scale);
  context.setLineDash([Math.max(3, scale * 3), Math.max(2, scale * 2)]);
  context.beginPath();
  context.moveTo(centerX - laneSpacing / 2, top);
  context.lineTo(centerX - laneSpacing / 2, centerY - halfRoad);
  context.moveTo(centerX + laneSpacing / 2, centerY + halfRoad);
  context.lineTo(centerX + laneSpacing / 2, top + worldSize);
  context.moveTo(left, centerY - laneSpacing / 2);
  context.lineTo(centerX - halfRoad, centerY - laneSpacing / 2);
  context.moveTo(centerX + halfRoad, centerY + laneSpacing / 2);
  context.lineTo(left + worldSize, centerY + laneSpacing / 2);
  context.stroke();
  context.setLineDash([]);

  context.fillStyle = "#318ecf";
  context.strokeStyle = "#edf7ff";
  context.lineWidth = 0.8;
  const vehicleSize = Math.max(2, scale * 1.5);
  for (const { x, y } of engine.vehicles()) {
    const px = left + x * scale - vehicleSize / 4;
    const py = top + y * scale - vehicleSize / 4;
    context.fillRect(px, py, vehicleSize, vehicleSize);
    context.strokeRect(px, py, vehicleSize, vehicleSize);
  }

  const northSouthGreen = engine.phase === 0;
  const offset = scale * 10;
  const lights = [
    [centerX - offset, centerY - offset, northSouthGreen],
    [centerX + offset, centerY + offset, northSouthGreen],
    [centerX + offset, centerY - offset, !northSouthGreen],
    [centerX - offset, centerY + offset, !northSouthGreen],
  ];
  for (const [x, y, isGreen] of lights) {
    context.beginPath();
    context.arc(x, y, 4, 0, Math.PI * 2);
    context.fillStyle = isGreen ? "#2dcc75" : "#e84242";
    context.fill();
    context.strokeStyle = "#191c1e";
    context.stroke();
  }

  context.fillStyle = "#20262a";
  context.font = "12px Segoe UI, sans-serif";
  context.textAlign = "center";
  context.textBaseline = "middle";
  context.fillText("BẮC", width / 2, top - 18);
  context.fillText("NAM", width / 2, top + worldSize + 18);
  context.textAlign = "left";
  context.fillText("TÂY", 12, centerY);
  context.textAlign = "right";
  context.fillText("ĐÔNG", width - 12, centerY);
}

function refresh() {
  if (engine === null) {
    draw();
    return;
  }
  const northSouthGreen = engine.phase === 0;
  document.querySelector("#phase").textContent = northSouthGreen
    ? "Đèn xanh: Bắc / Nam"
    : "Đèn xanh: Đông / Tây";
  document.querySelector("#signal-dot").className = northSouthGreen
    ? "signal-dot signal-ns"
    : "signal-dot signal-ew";
  document.querySelector("#progress").textContent =
    `Bước mô phỏng: ${engine.tick} / ${engine.config.steps}`;
  document.querySelector("#vehicles").textContent = String(engine.vehicleCount);
  document.querySelector("#departed").textContent = String(engine.departed);
  document.querySelector("#wait").textContent = engine.averageWaitingTime.toFixed(2);
  document.querySelector("#queue").textContent = engine.averageQueueLength.toFixed(2);
  draw();
}

for (const control of Object.values(controls)) {
  if (control !== controls.scenario
      && control !== controls.parallelMode
      && control !== controls.threadCount) {
    control.addEventListener("input", markDirty);
  }
}
controls.parallelMode.addEventListener("change", () => {
  controls.threadCount.disabled = !controls.parallelMode.checked;
  markDirty();
});
controls.threadCount.addEventListener("input", markDirty);
controls.scenario.addEventListener("change", applyScenario);
runButton.addEventListener("click", toggleRunning);
stepButton.addEventListener("click", () => { void advanceOnce(); });
resetButton.addEventListener("click", resetSimulation);
window.addEventListener("resize", resizeCanvas);

async function initialize() {
  const scenariosPath = window.location.pathname.endsWith("/web/")
    ? "../config/scenarios.json"
    : "./config/scenarios.json";
  const response = await fetch(scenariosPath);
  if (!response.ok) {
    throw new Error(`Không tải được kịch bản mô phỏng (${response.status}).`);
  }
  const scenarioData = await response.json();
  scenarios = scenarioData.scenarios;
  for (const scenario of scenarios) {
    const option = window.document.createElement("option");
    option.value = String(controls.scenario.options.length);
    option.textContent = scenario.name;
    controls.scenario.append(option);
  }
  resizeCanvas();
  applyScenario();
}

initialize().catch((error) => {
  statusMessage.textContent = error.message;
  runButton.disabled = true;
  stepButton.disabled = true;
  resetButton.disabled = true;
});
