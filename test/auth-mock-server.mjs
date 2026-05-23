import fs from "node:fs";
import net from "node:net";
import tls from "node:tls";
import { createRequire } from "node:module";

const require = createRequire(import.meta.url);
const nkeys = require("@nats-io/nkeys/lib/mod.js");

const host = process.env.MOCK_HOST || "0.0.0.0";
const port = Number(process.env.MOCK_PORT || "7422");
const authMode = process.env.AUTH_MODE || "none";
const expectedValues = process.env.EXPECTED_VALUES_FILE
  ? JSON.parse(fs.readFileSync(process.env.EXPECTED_VALUES_FILE, "utf8"))
  : {};
const nonce = process.env.AUTH_NONCE || expectedValues.nonce || "kinopio_nonce";
const expectedToken = process.env.EXPECTED_TOKEN || expectedValues.token || "";
const expectedUser = process.env.EXPECTED_USER || expectedValues.user || "";
const expectedPass = process.env.EXPECTED_PASS || expectedValues.pass || "";
const expectedJwt = process.env.EXPECTED_JWT || expectedValues.jwt || "";
const expectedNkey = process.env.EXPECTED_NKEY || expectedValues.nkey_public || "";
const timeoutMs = Number(process.env.MOCK_TIMEOUT_MS || "20000");
const tlsMode = authMode === "mtls";

const info = {
  server_id: "KINOPIO_AUTH_MOCK",
  server_name: "kinopio-auth-mock",
  version: "0.0.1",
  proto: 1,
  headers: false,
  auth_required: authMode !== "none" && authMode !== "mtls",
  tls_required: tlsMode,
  tls_available: tlsMode,
  max_payload: 1048576,
};

if (authMode === "nkey" || authMode === "creds") {
  info.nonce = nonce;
}

function fail(message) {
  console.error("FAIL", message);
  process.exit(1);
}

function pass(message) {
  console.log("PASS", message);
  process.exit(0);
}

function validateConnect(connectPayload, secureSocket) {
  if (connectPayload.protocol !== 1) {
    throw new Error(`unexpected protocol ${connectPayload.protocol}`);
  }

  switch (authMode) {
    case "none":
      if (connectPayload.auth_token || connectPayload.user || connectPayload.pass || connectPayload.nkey || connectPayload.jwt) {
        throw new Error("unexpected auth fields for none");
      }
      return "none";
    case "token":
      if (connectPayload.auth_token !== expectedToken) {
        throw new Error("token mismatch");
      }
      return "token";
    case "userpass":
      if (connectPayload.user !== expectedUser || connectPayload.pass !== expectedPass) {
        throw new Error("user/pass mismatch");
      }
      return "userpass";
    case "nkey": {
      if (connectPayload.nkey !== expectedNkey) {
        throw new Error("nkey mismatch");
      }
      const kp = nkeys.fromPublic(expectedNkey);
      const ok = kp.verify(Buffer.from(nonce), Buffer.from(connectPayload.sig, "base64"));
      if (!ok) {
        throw new Error("nkey signature verify failed");
      }
      return "nkey";
    }
    case "creds": {
      if (connectPayload.jwt !== expectedJwt) {
        throw new Error("jwt mismatch");
      }
      if (connectPayload.nkey !== expectedNkey) {
        throw new Error("creds nkey mismatch");
      }
      const kp = nkeys.fromPublic(expectedNkey);
      const ok = kp.verify(Buffer.from(nonce), Buffer.from(connectPayload.sig, "base64"));
      if (!ok) {
        throw new Error("creds signature verify failed");
      }
      return "creds";
    }
    case "mtls":
      if (!secureSocket) {
        throw new Error("secure socket missing");
      }
      const peer = secureSocket.getPeerCertificate();
      if (!peer || Object.keys(peer).length === 0) {
        throw new Error("peer certificate missing");
      }
      if (!secureSocket.authorized && secureSocket.authorizationError) {
        throw new Error(`peer certificate not authorized: ${secureSocket?.authorizationError || "unknown"}`);
      }
      return "mtls";
    default:
      throw new Error(`unsupported auth mode ${authMode}`);
  }
}

function readHandshake(socket, secureSocket) {
  let buffer = "";
  socket.on("data", (chunk) => {
    buffer += chunk.toString("utf8");
    const connectMatch = buffer.match(/^CONNECT ([^\r\n]+)\r\n/m);
    const pingSeen = buffer.includes("\r\nPING\r\n") || buffer.endsWith("PING\r\n");
    if (!connectMatch || !pingSeen) {
      return;
    }

    try {
      const connectPayload = JSON.parse(connectMatch[1]);
      const validated = validateConnect(connectPayload, secureSocket);
      socket.write("PONG\r\n");
      setTimeout(() => {
        socket.end();
        pass(validated);
      }, 50);
    } catch (error) {
      socket.write(`-ERR '${error.message}'\r\n`);
      setTimeout(() => fail(error.message), 50);
    }
  });
}

const timer = setTimeout(() => {
  fail("mock timeout");
}, timeoutMs);

const server = net.createServer((socket) => {
  socket.write(`INFO ${JSON.stringify(info)}\r\n`);

  if (!tlsMode) {
    readHandshake(socket, null);
    return;
  }

  const keyFile = process.env.MTLS_SERVER_KEY_FILE;
  const certFile = process.env.MTLS_SERVER_CERT_FILE;
  const caFile = process.env.MTLS_CA_FILE;
  if (!keyFile || !certFile || !caFile) {
    fail("missing mTLS files");
  }

  const serverKey = fs.readFileSync(keyFile);
  const serverCert = fs.readFileSync(certFile);
  const caCert = fs.readFileSync(caFile);
  const secureSocket = new tls.TLSSocket(socket, {
    isServer: true,
    key: serverKey,
    cert: serverCert,
    ca: caCert,
    secureContext: tls.createSecureContext({
      key: serverKey,
      cert: serverCert,
      ca: caCert,
    }),
    requestCert: true,
    rejectUnauthorized: true,
  });

  let secureReady = false;
  const onSecureReady = () => {
    if (secureReady) {
      return;
    }
    secureReady = true;
    readHandshake(secureSocket, secureSocket);
  };

  secureSocket.on("secure", onSecureReady);
  secureSocket.on("secureConnect", onSecureReady);

  secureSocket.on("error", (error) => {
    fail(`mTLS socket error: ${error.message}`);
  });
});

server.on("error", (error) => {
  clearTimeout(timer);
  fail(error.message);
});

server.listen(port, host, () => {
  console.log(`MOCK listening ${host}:${port} mode=${authMode}`);
});

process.on("exit", () => {
  clearTimeout(timer);
  server.close();
});
