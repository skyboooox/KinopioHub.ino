import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
const source = readFileSync(new URL('../src/vendor/espidf-nats/espidf_nats/tcp_transport.h', import.meta.url), 'utf8');
const method = source.slice(source.indexOf('    char* read_line('), source.indexOf('    char* read_bytes(')).replace(' override', '');
const fixture = `
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <algorithm>
#include <cstdint>
#define ESP_LOGE(...) ((void)0)
#define NATS_TLS_IS_RETRYABLE(x) false
constexpr int NATS_ERR_NOT_CONNECTED=1,NATS_ERR_SOCKET_FAILED=2,NATS_ERR_OUT_OF_MEMORY=3,portMAX_DELAY=0,MSG_PEEK=2,NATS_MAX_LINE_SIZE=4096;
unsigned long clockMs=0; int calls=0,mode=0; size_t fragment=10000; std::string wire;
namespace NATSUtil {unsigned long millis(){return clockMs;}}
void xSemaphoreTakeRecursive(void*,int){} void xSemaphoreGiveRecursive(void*){}
unsigned long pdMS_TO_TICKS(unsigned long n){return n;}
void vTaskDelay(unsigned long n){clockMs+=n;}
int mbedtls_ssl_read(void*,unsigned char*,size_t){return -1;}
int esp_tls_conn_read(void*,char*,size_t){return -1;}
int fakeRecv(int,char* p,size_t n,int flags){
 ++calls;
 if(mode==1 || wire.empty()){clockMs+=100;errno=EAGAIN;return -1;}
 if(mode==2 && calls==2){errno=EINTR;return -1;}
 size_t count=std::min(n,std::min(wire.size(),fragment));
 if(mode==3 && flags==0) count=std::min(count,size_t(2));
 memcpy(p,wire.data(),count); if(flags!=MSG_PEEK)wire.erase(0,count);return count;
}
#define recv fakeRecv
struct Transport {
 bool alive=true,using_mbedtls_directly=false; void* mbedtls_ssl=nullptr; void* tls=nullptr;
 struct {bool enabled=false;} tls_config;
 int sockfd=1,last_error=0;char socket_error[72]={};void*io_mutex=nullptr;
 bool is_connected(){return alive;}void disconnect(){alive=false;}
${method}
};
void check(Transport& t,const std::string& expected){char*p=t.read_line(8);assert(p);assert(p==expected);free(p);}
int main(){
 Transport t; wire="MSG subject 1 7\\r\\npayload\\r\\nPONG\\r\\n";
 check(t,"MSG subject 1 7");assert(wire=="payload\\r\\nPONG\\r\\n");assert(calls==2);
 fragment=1;wire="PING\\r\\nPONG\\r\\n";check(t,"PING");check(t,"PONG");assert(wire.empty());
 fragment=10000;mode=3;wire="PING\\r\\nNEXT";check(t,"PING");assert(wire=="NEXT");
 mode=2;calls=0;wire="PING\\r\\n";check(t,"PING");assert(t.alive);
 mode=0;calls=0;wire=std::string(300,'x')+"\\r\\nbody";check(t,std::string(300,'x'));assert(wire=="body");assert(calls==6);
 mode=1;clockMs=0;assert(t.read_line(8)==nullptr);assert(!t.alive);assert(clockMs>=3000&&clockMs<3200);
 puts("PASS: chunked lines preserve following bytes, fragmented/partial reads, retries, growth, and deadline");
}
`;
const dir=mkdtempSync(join(tmpdir(),'kinopio-line-chunks-'));
try {
 writeFileSync(join(dir,'test.cpp'),fixture);
 execFileSync('c++',['-std=c++17',join(dir,'test.cpp'),'-o',join(dir,'test')],{stdio:'inherit'});
 execFileSync(join(dir,'test'),[],{stdio:'inherit'});
} finally {rmSync(dir,{recursive:true,force:true});}
