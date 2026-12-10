export class PlanWorkerPool {
  constructor(routes, threadCount) {
    this.threadCount = threadCount;
    this.workers = [];
    this.pending = new Map();
    this.nextTaskId = 0;
    this.readySettled = false;
    this.ready = new Promise((resolve, reject) => {
      this.resolveReady = resolve;
      this.rejectReady = reject;
    });

    for (let index = 0; index < threadCount; index += 1) {
      const worker = new Worker(new URL("./plan-worker.mjs", import.meta.url), {
        type: "module",
      });
      worker.addEventListener("message", ({ data }) => this.handleMessage(data));
      worker.addEventListener("error", (error) => this.handleWorkerError(index, error));
      this.workers.push(worker);
      worker.postMessage({ type: "initialize", routes });
    }
  }

  handleMessage(data) {
    if (data.type === "ready") {
      this.readyCount = (this.readyCount ?? 0) + 1;
      if (this.readyCount === this.threadCount && !this.readySettled) {
        this.readySettled = true;
        this.resolveReady();
      }
      return;
    }

    if (data.type === "error") {
      this.rejectTask(data.taskId, new Error(data.message));
      return;
    }

    if (data.type === "planned") {
      this.resolveTask(data.taskId, data.speeds);
    }
  }

  handleWorkerError(index, event) {
    const activeTask = this.activeTasks?.get(index);
    const error = new Error(event.message || "Web Worker gặp lỗi.");
    if (activeTask !== undefined) {
      this.rejectTask(activeTask, error);
    }
    if (!this.readySettled) {
      this.readySettled = true;
      this.rejectReady(error);
    }
  }

  resolveTask(taskId, value) {
    const task = this.pending.get(taskId);
    if (task) {
      this.pending.delete(taskId);
      this.activeTasks.delete(task.workerIndex);
      task.resolve(value);
    }
  }

  rejectTask(taskId, error) {
    const task = this.pending.get(taskId);
    if (task) {
      this.pending.delete(taskId);
      this.activeTasks.delete(task.workerIndex);
      task.reject(error);
    }
  }

  async plan(plans, occupiedOffsets, settings) {
    await this.ready;
    this.activeTasks = new Map();
    const slices = this.workers.map((worker, workerIndex) => {
      const start = Math.floor(plans.length * workerIndex / this.threadCount);
      const end = Math.floor(plans.length * (workerIndex + 1) / this.threadCount);
      if (start === end) {
        return Promise.resolve([]);
      }
      const taskId = this.nextTaskId;
      this.nextTaskId += 1;

      return new Promise((resolve, reject) => {
        this.pending.set(taskId, { resolve, reject, workerIndex });
        this.activeTasks.set(workerIndex, taskId);
        try {
          worker.postMessage({
            type: "plan",
            taskId,
            plans: plans.slice(start, end),
            occupiedOffsets,
            settings,
          });
        } catch (error) {
          this.rejectTask(taskId, error);
        }
      });
    });
    return (await Promise.all(slices)).flat();
  }

  terminate() {
    for (const worker of this.workers) {
      worker.terminate();
    }
    const error = new Error("Bộ Web Workers đã được dừng.");
    for (const [taskId, task] of this.pending) {
      this.pending.delete(taskId);
      task.reject(error);
    }
    if (!this.readySettled) {
      this.readySettled = true;
      this.rejectReady(error);
    }
  }
}
