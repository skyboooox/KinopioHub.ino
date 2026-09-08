// Exercise bundled TLS readiness with buffered plaintext and an empty socket.
import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
const source = readFileSync(new URL('../src/vendor/espidf-nats/espidf_nats/tcp_transport.h', import.meta.url), 'utf8');
const method = source.slice(source.indexOf('    bool has_data_available('), source.indexOf('    int get_fd()')).replace(' override', '');
const test = `
#include <cassert>
#include <cstdio>
#include <sys/select.h>
int pending=0;
int mbedtls_ssl_get_bytes_avail(void*) {return pending;}
int esp_tls_get_bytes_avail(void*) {return pending;}
struct Transport {
  bool connected=true, using_mbedtls_directly=false;
  void *mbedtls_ssl=nullptr, *tls=nullptr;
  struct {bool enabled=false;} tls_config;
  bool is_connected(){return connected;}
  int get_fd(){return -1;}
${method}
};
int main(){
  Transport t;
  assert(!t.has_data_available(0));
  t.using_mbedtls_directly=true; t.mbedtls_ssl=&t; pending=5;
  assert(t.has_data_available(0));
  pending=0; assert(!t.has_data_available(0));
  t.using_mbedtls_directly=false; t.tls_config.enabled=true; t.tls=&t;
  pending=5; assert(t.has_data_available(0));
  t.connected=false; assert(!t.has_data_available(0));
  puts("PASS: TLS buffered frames remain readable without socket data");
}
`;
const dir = mkdtempSync(join(tmpdir(), 'kinopio-readiness-'));
try {
  writeFileSync(join(dir, 'test.cpp'), test);
  execFileSync('c++', ['-std=c++17', join(dir, 'test.cpp'), '-o', join(dir, 'test')], { stdio: 'inherit' });
  execFileSync(join(dir, 'test'), [], { stdio: 'inherit' });
} finally { rmSync(dir, { recursive: true, force: true }); }
