const MASK_64 = (1n << 64n) - 1n;
const GOLDEN_RATIO_64 = 0x9e3779b97f4a7c15n;
const FNV_OFFSET_BASIS = 14695981039346656037n;
const FNV_PRIME = 1099511628211n;
const HIGH_BIT = 1n << 63n;

const APPROACH_COUNT = 4;
const TURN_COUNT = 3;

function mix(value) {
  let mixed = (value + GOLDEN_RATIO_64) & MASK_64;
  mixed = ((mixed ^ (mixed >> 30n)) * 0xbf58476d1ce4e5b9n) & MASK_64;
  mixed = ((mixed ^ (mixed >> 27n)) * 0x94d049bb133111ebn) & MASK_64;
  return mixed ^ (mixed >> 31n);
}

function unitInterval(seed, key) {
  const bits = mix(seed ^ mix(key));
  return Number(bits >> 11n) / 9007199254740992;
}

function event(seed, key, probability) {
  return unitInterval(seed, key) < probability;
}

function turnFromSample(sample) {
  if (sample < 1 / 3) {
    return 0;
  }
  if (sample < 2 / 3) {
    return 1;
  }
  return 2;
}

function buildPath(approach, turn, size) {
  const center = Math.floor(size / 2);
  const points = [];

  for (let y = 0; y <= center - 3; y += 1) {
    points.push([center - 2, y]);
  }

  if (turn === 2) {
    points.push([center - 2, center - 2], [center - 3, center - 2]);
    for (let x = center - 3; x > 0; x -= 1) {
      points.push([x - 1, center - 2]);
    }
  } else if (turn === 1) {
    for (let y = center - 2; y < size; y += 1) {
      points.push([center - 2, y]);
    }
  } else {
    points.push([center - 2, center - 2]);
    for (let x = center - 1; x <= center + 2; x += 1) {
      points.push([x, center - 2]);
    }
    for (let y = center - 1; y <= center + 2; y += 1) {
      points.push([center + 2, y]);
    }
    for (let x = center + 3; x < size; x += 1) {
      points.push([x, center + 2]);
    }
  }

  for (let rotation = 0; rotation < approach; rotation += 1) {
    for (let index = 0; index < points.length; index += 1) {
      const [x, y] = points[index];
      points[index] = [size - 1 - y, x];
    }
  }

  return points.map(([x, y]) => y * size + x);
}

function buildRoutes(size) {
  return Array.from({ length: APPROACH_COUNT }, (_, approach) =>
    Array.from({ length: TURN_COUNT }, (_, turn) =>
      buildPath(approach, turn, size),
    ),
  );
}

export function computePlanSpeeds(plans, occupiedOffsets, routes, settings) {
  const occupied = new Set(occupiedOffsets);
  const entryProgress = Math.floor(settings.gridSize / 2) - 3;
  return plans.map((vehicle) => {
    const path = routes[vehicle.approach][vehicle.turn];
    let speed = Math.min(vehicle.speed + 1, settings.maxSpeed);
    const randomKey = 0x300000000n
      ^ ((settings.tick * GOLDEN_RATIO_64) & MASK_64)
      ^ vehicle.id;
    if (speed > 0
        && event(settings.seed, randomKey, settings.slowdownProbability)) {
      speed -= 1;
    }

    for (let distance = 1; distance <= speed; distance += 1) {
      const ahead = vehicle.progress + distance;
      if (ahead >= path.length) {
        break;
      }
      if (occupied.has(path[ahead])) {
        speed = distance - 1;
        break;
      }
    }

    const northSouth = vehicle.approach === 0 || vehicle.approach === 2;
    const green = northSouth === (settings.phase === 0);
    if (vehicle.progress < entryProgress && !green) {
      const distanceToStop = entryProgress - 1 - vehicle.progress;
      speed = Math.min(speed, distanceToStop);
    }
    return speed;
  });
}

function checkedConfig(config) {
  const seed = BigInt(config.seed);
  if (seed < 0n || seed > MASK_64) {
    throw new RangeError("Hạt giống phải nằm trong khoảng 0 đến 2^64−1.");
  }
  if (!Number.isInteger(config.grid_size) || config.grid_size < 50 || config.grid_size > 500) {
    throw new RangeError("Kích thước lưới phải nằm trong khoảng 50–500.");
  }
  if (!Number.isInteger(config.steps) || config.steps < 1 || config.steps > 10000000) {
    throw new RangeError("Số bước phải nằm trong khoảng 1–10.000.000.");
  }
  if (!Number.isInteger(config.max_speed) || config.max_speed < 1 || config.max_speed > 20) {
    throw new RangeError("Tốc độ tối đa phải nằm trong khoảng 1–20.");
  }
  for (const field of ["arrival_rate", "initial_density", "random_slowdown_probability"]) {
    if (!Number.isFinite(config[field]) || config[field] < 0 || config[field] > 1) {
      throw new RangeError(`${field} phải nằm trong khoảng 0–1.`);
    }
  }
  for (const field of ["north_south_green_ticks", "east_west_green_ticks"]) {
    if (!Number.isInteger(config[field]) || config[field] < 1 || config[field] > 1000000) {
      throw new RangeError("Thời lượng đèn xanh phải nằm trong khoảng 1–1.000.000 bước.");
    }
  }
  return { ...config, seed };
}

export class SimulationEngine {
  constructor(config) {
    this.config = checkedConfig(config);
    this.size = this.config.grid_size;
    this.tick = 0n;
    this.routes = buildRoutes(this.size);
    this.roadOffsets = [...new Set(this.routes.flat(2))].sort((a, b) => a - b);
    this.current = Array(this.size * this.size).fill(null);
    this.next = Array(this.size * this.size).fill(null);
    this.reserved = new Uint8Array(this.size * this.size);
    this.departed = 0n;
    this.departedWaitingTicks = 0n;
    this.queueSum = 0n;
    this.queueSamples = 0n;

    const entryProgress = Math.floor(this.size / 2) - 3;
    for (let approach = 0; approach < APPROACH_COUNT; approach += 1) {
      for (let progress = 0; progress < entryProgress; progress += 1) {
        const key = 0x100000000n + BigInt(approach) * BigInt(this.size) + BigInt(progress);
        if (!event(this.config.seed, key, this.config.initial_density)) {
          continue;
        }
        const turn = turnFromSample(unitInterval(this.config.seed, key ^ 0x400000000n));
        const offset = this.routes[approach][turn][progress];
        if (this.current[offset] === null) {
          this.current[offset] = {
            waitingTicks: 0n,
            id: key,
            speed: 0,
            approach,
            turn,
            progress,
          };
        }
      }
    }
  }

  get phase() {
    const northSouth = BigInt(this.config.north_south_green_ticks);
    const eastWest = BigInt(this.config.east_west_green_ticks);
    return this.tick % (northSouth + eastWest) < northSouth ? 0 : 1;
  }

  get vehicleCount() {
    let count = 0;
    for (const offset of this.roadOffsets) {
      count += this.current[offset] === null ? 0 : 1;
    }
    return count;
  }

  get averageWaitingTime() {
    return this.departed === 0n
      ? 0
      : Number(this.departedWaitingTicks) / Number(this.departed);
  }

  get averageQueueLength() {
    return this.queueSamples === 0n
      ? 0
      : Number(this.queueSum) / Number(this.queueSamples);
  }

  vehicles() {
    const result = [];
    for (const offset of this.roadOffsets) {
      const vehicle = this.current[offset];
      if (vehicle !== null) {
        result.push({ x: offset % this.size, y: Math.floor(offset / this.size), vehicle });
      }
    }
    return result;
  }

  insideIntersection(vehicle) {
    const offset = this.routes[vehicle.approach][vehicle.turn][vehicle.progress];
    if (offset === undefined) {
      return false;
    }
    const x = offset % this.size;
    const y = Math.floor(offset / this.size);
    const center = Math.floor(this.size / 2);
    return x >= center - 3 && x <= center + 3
      && y >= center - 3 && y <= center + 3;
  }

  isGreen(approach, phase = this.phase) {
    const northSouth = approach === 0 || approach === 2;
    return northSouth === (phase === 0);
  }

  prepareStep() {
    for (const offset of this.roadOffsets) {
      this.next[offset] = null;
    }

    const phase = this.phase;
    const plans = [];
    for (const offset of this.roadOffsets) {
      const vehicle = this.current[offset];
      if (vehicle !== null) {
        plans.push({ vehicle: { ...vehicle }, speed: 0 });
      }
    }
    return { phase, plans };
  }

  applyPlanSpeeds(plans, speeds) {
    if (speeds.length !== plans.length) {
      throw new Error("Số kết quả tính song song không khớp số xe.");
    }
    for (let index = 0; index < plans.length; index += 1) {
      plans[index].speed = speeds[index];
    }
  }

  finishStep(phase, plans) {
    const order = plans.map((_, index) => index);
    order.sort((left, right) => {
      const a = plans[left].vehicle;
      const b = plans[right].vehicle;
      const aInside = this.insideIntersection(a);
      const bInside = this.insideIntersection(b);
      if (aInside !== bInside) {
        return aInside ? -1 : 1;
      }
      const aGreen = this.isGreen(a.approach, phase);
      const bGreen = this.isGreen(b.approach, phase);
      if (aGreen !== bGreen) {
        return aGreen ? -1 : 1;
      }
      if (a.progress !== b.progress) {
        return b.progress - a.progress;
      }
      if (a.approach !== b.approach) {
        return a.approach - b.approach;
      }
      return a.id < b.id ? -1 : a.id > b.id ? 1 : 0;
    });

    for (const offset of this.roadOffsets) {
      this.reserved[offset] = 0;
    }

    let departures = 0n;
    let departureWaits = 0n;
    for (const planIndex of order) {
      const plan = plans[planIndex];
      const vehicle = { ...plan.vehicle };
      const path = this.routes[vehicle.approach][vehicle.turn];
      let speed = plan.speed;

      for (let distance = 1; distance <= speed; distance += 1) {
        const destinationProgress = vehicle.progress + distance;
        if (destinationProgress >= path.length) {
          break;
        }
        if (this.reserved[path[destinationProgress]] !== 0) {
          speed = distance - 1;
          break;
        }
      }

      const lastPathStep = Math.min(speed, path.length - 1 - vehicle.progress);
      for (let distance = 1; distance <= lastPathStep; distance += 1) {
        this.reserved[path[vehicle.progress + distance]] = 1;
      }

      if (vehicle.progress + speed >= path.length) {
        departures += 1n;
        departureWaits += vehicle.waitingTicks;
        continue;
      }

      if (speed === 0) {
        vehicle.waitingTicks += 1n;
      }
      vehicle.speed = speed;
      vehicle.progress += speed;
      this.next[path[vehicle.progress]] = vehicle;
    }

    for (let direction = 0; direction < APPROACH_COUNT; direction += 1) {
      const arrivalKey = (0x200000000n + this.tick * 4n + BigInt(direction)) & MASK_64;
      const entrance = this.routes[direction][1][0];
      if (this.next[entrance] === null
          && event(this.config.seed, arrivalKey, this.config.arrival_rate)) {
        const turn = turnFromSample(
          unitInterval(this.config.seed, arrivalKey ^ 0x400000000n),
        );
        this.next[entrance] = {
          waitingTicks: 0n,
          id: arrivalKey | HIGH_BIT,
          speed: 0,
          approach: direction,
          turn,
          progress: 0,
        };
      }
    }

    this.departed += departures;
    this.departedWaitingTicks += departureWaits;
    [this.current, this.next] = [this.next, this.current];
    let stopped = 0n;
    for (const offset of this.roadOffsets) {
      const vehicle = this.current[offset];
      if (vehicle !== null && vehicle.speed === 0) {
        stopped += 1n;
      }
    }
    this.queueSum += stopped;
    this.queueSamples += 1n;
    this.tick += 1n;
  }

  step() {
    const { phase, plans } = this.prepareStep();
    const occupiedOffsets = [];
    for (const offset of this.roadOffsets) {
      if (this.current[offset] !== null) {
        occupiedOffsets.push(offset);
      }
    }
    const speeds = computePlanSpeeds(plans.map((plan) => plan.vehicle),
      occupiedOffsets, this.routes, {
        seed: this.config.seed,
        tick: this.tick,
        phase,
        gridSize: this.size,
        maxSpeed: this.config.max_speed,
        slowdownProbability: this.config.random_slowdown_probability,
      });
    this.applyPlanSpeeds(plans, speeds);
    this.finishStep(phase, plans);
  }

  async stepParallel(workerPool) {
    const { phase, plans } = this.prepareStep();
    const occupiedOffsets = [];
    for (const offset of this.roadOffsets) {
      if (this.current[offset] !== null) {
        occupiedOffsets.push(offset);
      }
    }
    const speeds = await workerPool.plan(
      plans.map((plan) => plan.vehicle),
      occupiedOffsets,
      {
        seed: this.config.seed,
        tick: this.tick,
        phase,
        gridSize: this.size,
        maxSpeed: this.config.max_speed,
        slowdownProbability: this.config.random_slowdown_probability,
      },
    );
    this.applyPlanSpeeds(plans, speeds);
    this.finishStep(phase, plans);
  }

  runSteps(count) {
    for (let step = 0; step < count; step += 1) {
      this.step();
    }
  }

  stateHash() {
    let hash = FNV_OFFSET_BASIS;
    const mixByte = (byte) => {
      hash = ((hash ^ BigInt(byte)) * FNV_PRIME) & MASK_64;
    };

    for (let shift = 0n; shift < 64n; shift += 8n) {
      mixByte(Number((this.tick >> shift) & 0xffn));
    }
    for (let shift = 0n; shift < 32n; shift += 8n) {
      mixByte((this.size >>> Number(shift)) & 0xff);
    }
    for (const cell of this.current) {
      mixByte(cell === null ? 0 : 1);
      if (cell === null) {
        continue;
      }
      for (let shift = 0n; shift < 64n; shift += 8n) {
        mixByte(Number((cell.id >> shift) & 0xffn));
        mixByte(Number((cell.waitingTicks >> shift) & 0xffn));
      }
      for (let shift = 0n; shift < 32n; shift += 8n) {
        mixByte((cell.speed >>> Number(shift)) & 0xff);
        mixByte((cell.progress >>> Number(shift)) & 0xff);
      }
      mixByte(cell.approach);
      mixByte(cell.turn);
    }
    return hash;
  }
}
