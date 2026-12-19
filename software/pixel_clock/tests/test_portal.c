#include <assert.h>
#include <stdio.h>
#include "../ap/portal_form.h"

#define HOST "Host: 192.168.4.1\r\n"
#define POST "POST /wifi HTTP/1.1\r\n" HOST
#define ORIGIN "Origin: http://192.168.4.1\r\n"
#define TYPE "content-type: application/x-www-form-urlencoded\r\n"
#define LENGTH "Content-Length: 34\r\n"
#define TEST_HEADER(s,expected) do { char buf[]=s "\r\n"; assert(parse_headers(buf)==(expected)); } while(0)
#define INVALID(s) do { char buf[]=s; assert(!parse_form(buf,&cfg)); } while(0)

int main(void)
{
    TEST_HEADER("GET / HTTP/1.1\r\n" HOST,0);
    TEST_HEADER(POST ORIGIN TYPE LENGTH,34);
    TEST_HEADER(POST TYPE LENGTH,-1);
    TEST_HEADER(POST ORIGIN TYPE LENGTH LENGTH,-1);
    TEST_HEADER(POST ORIGIN TYPE LENGTH "Transfer-Encoding: chunked\r\n",-1);
    TEST_HEADER(POST ORIGIN TYPE "Content-Length: 4000\r\n",-1);
    TEST_HEADER(POST "Origin: http://example.invalid\r\n" TYPE LENGTH,-1);
    TEST_HEADER("GET / HTTP/1.1\r\nHost: example.invalid\r\n",-1);
    pc_wifi cfg={0};
    char form[]="password=abc%26d%2Be%3Df%25&ssid=%E5%AE%B6+WiFi+";
    assert(parse_form(form,&cfg));
    assert(!strcmp(cfg.ssid,"家 WiFi ") && !strcmp(cfg.password,"abc&d+e=f%"));
    INVALID("ssid=X&password=1234567");
    INVALID("ssid=X&password=12345678&ssid=Y");
    INVALID("ssid=&password=12345678");
    INVALID("ssid=X%00&password=12345678");
    INVALID("ssid=X&password=12345678%0A");
    INVALID("ssid=X&password=12345678%");
    INVALID("ssid=X&password=12345678%G1");
    INVALID("ssid=X&password=12345678&");
    INVALID("ssid=123456789012345678901234567890123&password=12345678");
    assert(!strcmp(cfg.ssid,"家 WiFi "));
    char edge[140];
    snprintf(edge,sizeof(edge),"ssid=%032u&password=%063u",1u,1u);
    assert(parse_form(edge,&cfg));
    snprintf(edge,sizeof(edge),"ssid=%032u&password=%064u",1u,1u);
    assert(!parse_form(edge,&cfg));
    puts("PASS: AP origin, bounded headers, UTF-8, form decoding and limits");
}
