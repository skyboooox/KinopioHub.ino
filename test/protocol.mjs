import { spawnSync } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
const cwd = resolve(import.meta.dirname, '..');
const output = mkdtempSync(join(tmpdir(), 'kinopio-protocol-'));
try {
  for (const [command, args] of [
    [process.env.CXX || 'c++', ['-std=c++17', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-Isrc', '-I.pio/libdeps/esp32dev/ArduinoJson/src', 'test/protocol.cpp', 'src/core/Protocol.cpp', '-o', join(output, 'protocol')]],
    [join(output, 'protocol'), []],
    [process.env.CXX || 'c++', ['-std=c++17', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-Itest/native', '-I.pio/libdeps/esp32dev/ArduinoJson/src', 'test/memory.cpp', '-o', join(output, 'memory')]],
    [join(output, 'memory'), []],
  ]) {
    const result = spawnSync(command, args, { cwd, stdio: 'inherit' });
    if (result.error) throw result.error;
    if (result.status !== 0) throw new Error(`${command} failed: ${result.status}`);
  }
} finally { rmSync(output, { recursive: true, force: true }); }
