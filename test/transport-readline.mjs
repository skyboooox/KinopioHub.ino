// Exercise the bundled transport read wrapper and parser entry on failed reads.
import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
const source = readFileSync(new URL('../src/vendor/espidf-nats/espidf_nats/nats_client.h', import.meta.url), 'utf8');
const start = source.indexOf('        char* client_readline(');
const wrapper = source.slice(start, source.indexOf('            // Legacy socket mode', start));
const recvStart = source.indexOf('        void recv()');
const entry = source.slice(recvStart, source.indexOf('            // Handle INFO', recvStart));
const test = `
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#define ESP_LOGE(...) ((void)0)
struct Transport {
  bool connected=true, empty=false;
  bool is_connected(){return connected;}
  char* read_line(size_t){connected=false; return empty ? strdup("") : nullptr;}
  int get_last_error(){return 42;}
};
struct Client {
  Transport *transport;
  int last_error_code=0, parsed=0;
  bool disconnected=false;
  void disconnect(){disconnected=true;}
${wrapper}
  return nullptr;
  }
${entry}
  ++parsed;
  free(buf);
  }
};
int main(){
  Transport io; Client c; c.transport=&io;
  c.recv(); assert(c.disconnected); assert(c.last_error_code==42); assert(c.parsed==0);
  io.connected=true; io.empty=true; c.disconnected=false;
  c.recv(); assert(c.disconnected); assert(c.last_error_code==42); assert(c.parsed==0);
  puts("PASS: null and disconnected empty line reads never enter parser");
}
`;
const dir = mkdtempSync(join(tmpdir(), 'kinopio-readline-'));
try {
  writeFileSync(join(dir, 'test.cpp'), test);
  execFileSync('c++', ['-std=c++17', join(dir, 'test.cpp'), '-o', join(dir, 'test')], { stdio: 'inherit' });
  execFileSync(join(dir, 'test'), [], { stdio: 'inherit' });
} finally { rmSync(dir, { recursive: true, force: true }); }
