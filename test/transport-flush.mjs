// Exercise the exact bundled flush body with deterministic I/O and clock stubs.
import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
const source = readFileSync(new URL('../src/vendor/espidf-nats/espidf_nats/nats_client.h', import.meta.url), 'utf8');
const method = source.slice(source.indexOf('        bool flush(unsigned long'), source.indexOf('        void drain(unsigned long'));
const receipts = source.slice(source.indexOf('        uint64_t begin_flush()'), source.indexOf('        bool flush(unsigned long'));
const test = `
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <sys/select.h>
using SemaphoreHandle_t = void*;
constexpr int portMAX_DELAY=0, NATS_ERR_NOT_CONNECTED=1, NATS_ERR_TIMEOUT=2, ESP_OK=0;
const char* NATS_CTRL_PING="PING";
unsigned long clockMs=0;
void xSemaphoreTakeRecursive(void*,int){}
void xSemaphoreGiveRecursive(void*){}
unsigned long pdMS_TO_TICKS(unsigned long n){return n;}
void vTaskDelay(unsigned long n){clockMs+=n;}
int esp_tls_get_conn_sockfd(void*,int*){return 0;}
namespace NATSUtil { unsigned long millis(){return clockMs;} }
struct FakeTransport {
  int event=0;
  int backlog=0;
  bool has_data_available(int wait) {
    if(backlog>0) return true;
    clockMs+=wait;
    return (event==0 && clockMs>=20) || (event==1 && clockMs>=300);
  }
};
struct Client {
  bool connected=true;
  uint64_t received_pongs=0;
  int last_error_code=0, outstanding_pings=1, sockfd=-1;
  void *state_mutex=nullptr,*recv_mutex=nullptr,*tls=nullptr;
  struct {bool enabled=false;} tls_config;
  FakeTransport* transport;
  bool drop=false;
  void send(const char*){}
  void recv(){if(transport->backlog>0){--transport->backlog; ++clockMs; return;} ++transport->event; --outstanding_pings; ++received_pongs; if(drop) connected=false;}
${receipts}
${method}
};
int main() {
  FakeTransport io; Client c; c.transport=&io;
  assert(c.flush(1000)); assert(clockMs>=300); assert(io.event==2);
  clockMs=0; io.event=0; c.outstanding_pings=1;
  assert(!c.flush(100)); assert(io.event==1);
  assert(c.last_error_code==NATS_ERR_TIMEOUT);
  clockMs=0; io.event=0; io.backlog=128; c.outstanding_pings=1;
  assert(c.flush(500)); assert(clockMs<500); assert(io.backlog==0);
  clockMs=0; io.event=0; c.outstanding_pings=1; c.drop=true;
  assert(!c.flush(1000));
  c.connected=false; assert(!c.flush(1000));
  c.connected=true;c.drop=false;c.outstanding_pings=1;c.received_pongs=50;
  const auto receipt=c.begin_flush();assert(receipt==52);
  assert(!c.flush_complete(receipt));
  --c.outstanding_pings;++c.received_pongs;
  assert(!c.flush_complete(receipt));
  --c.outstanding_pings;++c.received_pongs;
  assert(c.flush_complete(receipt));
  c.connected=false;assert(!c.flush_complete(receipt));
  puts("PASS: nonblocking receipts and older PONG cannot complete flush; timeout and disconnect fail");
}
`;
const dir = mkdtempSync(join(tmpdir(), 'kinopio-flush-'));
try {
  writeFileSync(join(dir, 'test.cpp'), test);
  execFileSync('c++', ['-std=c++17', join(dir, 'test.cpp'), '-o', join(dir, 'test')], { stdio: 'inherit' });
  execFileSync(join(dir, 'test'), [], { stdio: 'inherit' });
} finally { rmSync(dir, { recursive: true, force: true }); }
