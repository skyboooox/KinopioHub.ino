// Execute the exact upstream send body against deterministic socket results.
import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
const source = readFileSync(new URL('../src/vendor/espidf-nats/espidf_nats/tcp_transport.h', import.meta.url), 'utf8');
const method = source.slice(source.indexOf('    int send_data('), source.indexOf('    int send_line(')).replace(' override', '');
const fixture = `
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <string>
#include <unistd.h>
#define ESP_LOGE(...) ((void)0)
#define NATS_TLS_IS_RETRYABLE(x) false
constexpr int NATS_ERR_NOT_CONNECTED=1,NATS_ERR_SOCKET_FAILED=2,portMAX_DELAY=0;
unsigned long clockMs=0; int calls=0,mode=0; std::string received;
namespace NATSUtil {unsigned long millis(){return clockMs;}}
void xSemaphoreTakeRecursive(void*,int){} void xSemaphoreGiveRecursive(void*){}
unsigned long pdMS_TO_TICKS(unsigned long n){return n;}
void vTaskDelay(unsigned long n){clockMs+=n;}
int mbedtls_ssl_write(void*,const unsigned char*,size_t){return -1;}
int esp_tls_conn_write(void*,const char*,size_t){return -1;}
ssize_t fakeSend(int,const void* p,size_t n,int){
 ++calls;
 if(mode==1){clockMs+=1000;errno=EAGAIN;return -1;}
 if(mode==2){errno=ECONNRESET;return -1;}
 if(calls<=2){clockMs+=100;errno=calls==1?EAGAIN:EINTR;return -1;}
 size_t count=calls==3?2:n;received.append((const char*)p,count);return count;
}
#define send fakeSend
struct Transport {
 bool alive=true,using_mbedtls_directly=false; void* mbedtls_ssl=nullptr; void* tls=nullptr;
 struct {bool enabled=false;} tls_config;
 int sockfd=1,last_error=0;char socket_error[72]={};void*io_mutex=nullptr;
 bool is_connected(){return alive;}void disconnect(){alive=false;}
${method}
};
int main(){
 Transport t;assert(t.send_data("abcde",5)==5);assert(received=="abcde");assert(t.alive);assert(calls==4);
 mode=1;calls=0;clockMs=0;assert(t.send_data("abcde",5)==-1);assert(!t.alive);assert(clockMs>=3000&&clockMs<4100);
 mode=2;calls=0;clockMs=0;t.alive=true;assert(t.send_data("abcde",5)==-1);assert(!t.alive);assert(calls==1);
 puts("PASS: EAGAIN/EINTR resume, partial sends preserve bytes, deadline and fatal errors disconnect");
}
`;
const directory=mkdtempSync(join(tmpdir(),'kinopio-send-'));
try {
 writeFileSync(join(directory,'test.cpp'),fixture);
 execFileSync('c++',['-std=c++17',join(directory,'test.cpp'),'-o',join(directory,'test')],{stdio:'inherit'});
 execFileSync(join(directory,'test'),[],{stdio:'inherit'});
} finally {rmSync(directory,{recursive:true,force:true});}
