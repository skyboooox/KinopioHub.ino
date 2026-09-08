// Exercise the adapter's native verification callback with parsed-date fixtures.
import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execFileSync } from 'node:child_process';
const source = readFileSync(new URL('../src/transport/NatsTransport.cpp', import.meta.url), 'utf8');
const method = source.slice(source.indexOf('int certificateDates('), source.indexOf('\n}\n#define NATS_CERT_VERIFY_CALLBACK'));
const test = `
#include <ctime>
#include <cstdint>
#include <cstddef>
#include <cassert>
#include <cstdio>
struct mbedtls_x509_time { int year,mon,day,hour,min,sec; };
struct mbedtls_x509_crt { mbedtls_x509_time valid_from,valid_to; };
constexpr uint32_t MBEDTLS_X509_BADCERT_EXPIRED=1, MBEDTLS_X509_BADCERT_FUTURE=512;
time_t testNow=1735689600;
time_t testTime(time_t*) {return testNow;}
#define time testTime
${method}
int main() {
 mbedtls_x509_crt c{{2024,1,1,0,0,0},{2026,1,1,0,0,0}};
 uint32_t flags=8; certificateDates(nullptr,&c,0,&flags); assert(flags==8);
 c.valid_to={2024,12,31,23,59,59}; flags=8; certificateDates(nullptr,&c,1,&flags); assert(flags==9);
 c.valid_from={2025,1,1,0,0,1}; c.valid_to={2026,1,1,0,0,0}; flags=0; certificateDates(nullptr,&c,2,&flags); assert(flags==512);
 c.valid_from=c.valid_to={2025,1,1,0,0,0}; flags=0; certificateDates(nullptr,&c,0,&flags); assert(flags==0);
 testNow=0; flags=8; certificateDates(nullptr,&c,0,&flags); assert(flags==520);
 puts("PASS: valid, expired, future, inclusive boundary, unset clock, existing flags");
}
`;
const dir=mkdtempSync(join(tmpdir(),'kinopio-dates-'));
try {
 writeFileSync(join(dir,'test.cpp'),test);
 execFileSync('c++',['-std=c++17',join(dir,'test.cpp'),'-o',join(dir,'test')],{stdio:'inherit'});
 execFileSync(join(dir,'test'),[],{stdio:'inherit'});
} finally {rmSync(dir,{recursive:true,force:true});}
