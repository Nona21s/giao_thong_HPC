import assert from "node:assert/strict";

import {
  computePlanSpeeds,
  SimulationEngine,
} from "../web/simulation.mjs";

const config = {
  grid_size: 100,
  steps: 160,
  arrival_rate: 0.22,
  initial_density: 0.08,
  seed: 987654n,
  north_south_green_ticks: 30,
  east_west_green_ticks: 30,
  max_speed: 5,
  random_slowdown_probability: 0.1,
};

const engine = new SimulationEngine(config);
engine.runSteps(160);
assert.equal(engine.stateHash().toString(), "18302933733561955995");
assert.equal(engine.tick, 160n);

for (const threadCount of [1, 2, 4, 8]) {
  const parallel = new SimulationEngine(config);
  const pool = {
    threadCount,
    async plan(plans, occupiedOffsets, settings) {
      const results = [];
      for (let worker = 0; worker < threadCount; worker += 1) {
        const start = Math.floor(plans.length * worker / threadCount);
        const end = Math.floor(plans.length * (worker + 1) / threadCount);
        results.push(...computePlanSpeeds(
          plans.slice(start, end),
          occupiedOffsets,
          parallel.routes,
          settings,
        ));
      }
      return results;
    },
  };
  for (let step = 0; step < 160; step += 1) {
    await parallel.stepParallel(pool);
  }
  assert.equal(parallel.stateHash(), engine.stateHash(),
    `parallel browser result must match at ${threadCount} workers`);
}

console.log("Sequential and 1/2/4/8-worker browser simulations match native state hash.");
