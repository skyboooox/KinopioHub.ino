import KinopioHub from "kinopio-hub";

const hub = new KinopioHub({
  servers: ["wss://demo.nats.io:8443"],
  autoRetry: false,
});

const selftest = hub.getScope("interop").getVariable("js_selftest");
const esp32Service = hub.getScope("interop").getVariable("esp32_service");
const esp32Inbox = hub.getScope("interop").getVariable("js_to_esp32");
const esp32Outbox = hub.getScope("interop").getVariable("esp32_to_js");
const requireEsp32 = process.env.KINOPIO_REQUIRE_ESP32 === "1";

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

try {
  await hub.connected();

  const readySignal = deferredSignal("ESP32 ready", 15000);
  const jsSelftestSignal = deferredSignal("ESP32 js-selftest", 15000);

  await esp32Outbox.sub((message) => {
    console.log("ESP32_PUB", JSON.stringify(message));
    if (message?.ready === true) {
      readySignal.resolve(message);
    }
    if (message?.jsSelftestOk === true) {
      jsSelftestSignal.resolve(message);
    }
  });

  await selftest.serve(async (request) => {
    return {
      ok: true,
      echo: request,
      source: "kinopio-hub",
    };
  });

  const selftestResponse = await selftest.req({ from: "npm", type: "selftest" }, { timeout: 4000 });
  console.log("SELFTEST", JSON.stringify(selftestResponse));

  try {
    const readyMessage = await readySignal.promise;
    console.log("ESP32_READY", JSON.stringify(readyMessage));
  } catch (error) {
    if (requireEsp32) {
      throw error;
    }
    console.error("WARN", error.message);
  }

  await esp32Inbox.pub({ from: "npm", type: "pub" });

  try {
    const esp32Response = await esp32Service.req({ from: "npm", type: "request" }, { timeout: 4000 });
    console.log("ESP32", JSON.stringify(esp32Response));
  } catch (error) {
    if (requireEsp32) {
      throw error;
    }
    console.error("WARN", error.message);
  }

  try {
    const jsSelftestNotice = await jsSelftestSignal.promise;
    console.log("ESP32_JS_SELFTEST", JSON.stringify(jsSelftestNotice));
  } catch (error) {
    if (requireEsp32) {
      throw error;
    }
    console.error("WARN", error.message);
  }
} catch (error) {
  console.error("FAIL", error.message);
  process.exitCode = 1;
} finally {
  await hub.dispose();
}
