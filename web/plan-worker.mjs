import { computePlanSpeeds } from "./simulation.mjs";

let routes = null;

self.addEventListener("message", ({ data }) => {
  if (data.type === "initialize") {
    routes = data.routes;
    self.postMessage({ type: "ready" });
    return;
  }

  if (data.type !== "plan" || routes === null) {
    return;
  }

  try {
    const speeds = computePlanSpeeds(
      data.plans,
      data.occupiedOffsets,
      routes,
      data.settings,
    );
    self.postMessage({ type: "planned", taskId: data.taskId, speeds });
  } catch (error) {
    self.postMessage({
      type: "error",
      taskId: data.taskId,
      message: error.message,
    });
  }
});
