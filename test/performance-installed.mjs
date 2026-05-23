import KinopioHub from "kinopio-hub";

const hub = new KinopioHub({
  servers: ["wss://demo.nats.io:8443"],
  autoRetry: false,
});

const selftest = hub.getScope("interop").getVariable("js_selftest");
const esp32Service = hub.getScope("interop").getVariable("esp32_service");
const esp32Inbox = hub.getScope("interop").getVariable("js_to_esp32");
const esp32Outbox = hub.getScope("interop").getVariable("esp32_to_js");

function deferredSignal(name, timeoutMs) {
  let resolveSignal;
  let rejectSignal;
  const promise = new Promise((resolve, reject) => {
    resolveSignal = resolve;
    rejectSignal = reject;
  });
  promise.catch(() => undefined);
  const timer = setTimeout(() => rejectSignal(new Error(`${name} timeout`)), timeoutMs);
  return {
    promise,
    resolve(value) {
      clearTimeout(timer);
      resolveSignal(value);
    },
  };
}

function waitForAck(targetCount, timeoutMs) {
  let resolveSignal;
  let rejectSignal;
  const promise = new Promise((resolve, reject) => {
    resolveSignal = resolve;
    rejectSignal = reject;
  });
  promise.catch(() => undefined);
  const timer = setTimeout(() => rejectSignal(new Error(`ESP32 pub/sub ack ${targetCount} timeout`)), timeoutMs);
  return {
    promise,
    resolve() {
      clearTimeout(timer);
      resolveSignal({ ackCount: targetCount });
    },
  };
}

try {
  const readySignal = deferredSignal("ESP32 ready", 15000);
  let pendingAck = null;
  let ackCount = 0;
  let requestCount = 0;
  const startedAt = Date.now();

  await hub.connected();

  await esp32Outbox.sub((message) => {
    if (message?.ready === true) {
      readySignal.resolve(message);
    }
    if (message?.pubAck === true) {
      ackCount += 1;
      if (pendingAck !== null && ackCount >= pendingAck.targetCount) {
        pendingAck.signal.resolve();
        pendingAck = null;
      }
    }
  });

  await selftest.serve(async (request) => {
    return {
      ok: true,
      echo: request,
      source: "kinopio-hub",
    };
  });

  const readyMessage = await readySignal.promise;
  console.log("ESP32_READY", JSON.stringify(readyMessage));

  for (let index = 0; index < 100; index += 1) {
    let acknowledged = false;
    for (let attempt = 1; attempt <= 3 && !acknowledged; attempt += 1) {
      const targetCount = ackCount + 1;
      const signal = waitForAck(targetCount, 8000);
      pendingAck = { targetCount, signal };
      await esp32Inbox.pub({ from: "npm", type: "pub", index, attempt });
      try {
        await signal.promise;
        acknowledged = true;
      } catch (error) {
        pendingAck = null;
        if (attempt === 3) {
          throw error;
        }
      }
    }
  }
  console.log("PUBSUB_100", JSON.stringify({ ackCount }));

  for (let index = 0; index < 100; index += 1) {
    const response = await esp32Service.req({ from: "npm", type: "request", index }, { timeout: 4000 });
    if (response?.from !== "esp32" || response?.transport !== "tcp+tls") {
      throw new Error(`unexpected response at index ${index}`);
    }
    requestCount += 1;
  }

  console.log(
    "REQREP_100",
    JSON.stringify({
      requestCount,
      durationMs: Date.now() - startedAt,
    }),
  );
} catch (error) {
  console.error("FAIL", error.message);
  process.exitCode = 1;
} finally {
  await hub.dispose();
}
