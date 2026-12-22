#include <assert.h>
#include <stdio.h>
#include <time.h>
#include "../ap/control.h"
#include "../ap/weather_draw.h"

#define HEADER "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" \
    "latitude,longitude,elevation,utc_offset_seconds,timezone,timezone_abbreviation\n" \
    "30.26,120.14,11,0,GMT,GMT\n\ntime,temperature_2m (°C),weather_code (wmo code),is_day ()\n"

static void settings(void)
{
    wx_city c;
    pc_command cmd=pc_parse_command("weather=1,302937,1201614,e69dade5b79e");
    assert(cmd.field==PC_WEATHER && wx_parse_city(cmd.pixels,&c));
    assert(c.lat==302937 && c.lon==1201614 && c.enabled && c.version==1);
    assert(wx_parse_city("0,-900000,-1800000,61",&c) && !c.enabled);
    const char *bad[]={"","1","2,0,0,61","0,1,2,","0,1,2,1","0,1,2,zz",
        "1,900001,0,6a","1,1,-1800001,6a","1,-,1,67","1,1,2,61&test=0","1,1,2,61\""};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!wx_parse_city(bad[i],&c));
    char long_name[128]="1,1,2,";
    memset(long_name+6,'a',98);
    assert(!wx_parse_city(long_name,&c));
    long_name[102]=0;
    assert(wx_parse_city(long_name,&c));
    c.name[0]='"';
    assert(!wx_valid_city(&c));
}

static void cache(void)
{
    const unsigned t=1797774300;
    assert(wx_utc(0,50)==0);
    assert(wx_utc(((uint64_t)t+2208988800u+28800)*1000+1,2000000)==t+2);
    wx_state w={.city.enabled=1};
    assert(wx_quality(&w,t,PC_SYNCED)==0);
    assert(wx_parse_response(HEADER "1797774300,-0.5,73,0\n",t,&w.data));
    assert(w.data.degrees==-1 && w.data.code==73 && !w.data.day);
    assert(wx_parse_response(HEADER "1797774300,24.5,2,1\r\n",t,&w.data));
    assert(w.data.degrees==25 && w.data.day);
    assert(wx_quality(&w,t,PC_SYNCED)==1);
    assert(wx_quality(&w,t+1,PC_JOINING)==2);
    w.failed=1;
    assert(wx_quality(&w,t,PC_SYNCED)==2);
    assert(wx_quality(&w,t+7200,PC_OFFLINE)==2);
    assert(!wx_quality(&w,t+7201,PC_SYNCED));
    assert(!wx_quality(&w,t-301,PC_SYNCED));
    assert(!wx_parse_response(HEADER "1797774300,99.5,2,1\n",t,&w.data));
    assert(!wx_parse_response(HEADER "1797774300,0.1,4,0\n",t,&w.data));
    assert(!wx_parse_response(HEADER "1797774300,NaN,1,1\n",t,&w.data));
    assert(!wx_parse_response(HEADER "1797774300,9.1,0,1",t,&w.data));
    assert(!wx_parse_response(HEADER "1797774300,9.1,0,1\n",t+7201,&w.data));
    assert(!wx_parse_response("HTTP/1.1 500 Error\r\n\r\n",t,&w.data));
    assert(w.data.degrees==25 && w.data.stamp==t);
    uint64_t start=0;
    assert(!wx_phase(&start,10,1));
    assert(!wx_phase(&start,30000009,1));
    assert(wx_phase(&start,30000010,1)==1);
    assert(wx_phase(&start,35000009,1)==20);
    assert(!wx_phase(&start,35000010,1));
    assert(wx_phase(&start,65000010,1)==1);
    assert(!wx_phase(&start,65000011,0) && !start);
    assert(!wx_phase(&start,68000000,1));
}

static void render(void)
{
    matrix_t m={.layout=COLUMN_SNAKE};
    uint32_t frame[MATRIX_COUNT];
    int temps[]={-99,-10,-1,0,9,10,88,99};
    for (unsigned c=0;c<=99;c++) if (wx_valid_code(c))
        for (unsigned day=0;day<=1;day++)
        for (unsigned i=0;i<sizeof(temps)/sizeof(*temps);i++)
        for (unsigned b=25;b<=100;b+=25)
        for (unsigned f=0;f<4;f++) {
            wx_sample w={1,temps[i],c,day};
            m.brightness=b;
            m.hide_colon=1;
            wx_draw(&m,&w,f,1+f%2);
            assert(!m.hide_colon);
            matrix_encode(&m,frame);
            unsigned sum=0,icon=0;
            for (unsigned j=0;j<MATRIX_COUNT;j++) {
                uint32_t v=frame[j];
                assert((v>>24)<=8 && ((v>>16)&255)<=8 && ((v>>8)&255)<=8);
                sum+=matrix_cost(v);
                if (j<64 && v) icon++;
            }
            assert(icon && sum<=MATRIX_BUDGET);
            assert(!!frame[matrix_index(m.layout,31,7)]==(int)(f%2));
            if (w.degrees<0) assert(frame[matrix_index(m.layout,w.degrees<=-10?8:14,3)]);
        }
}

int main(int argc,char **argv)
{
    settings();
    cache();
    render();
    if (argc==2) {
        FILE *f=fopen(argv[1],"rb");
        assert(f);
        char buf[2048]={0};
        size_t n=fread(buf,1,sizeof(buf)-1,f);
        fclose(f);
        wx_sample w;
        assert(n && n<sizeof(buf)-1 && wx_parse_response(buf,(uint32_t)time(NULL),&w));
        printf("PASS: live HTTP response, stamp=%u temp=%d code=%u day=%u\n",
               w.stamp,w.degrees,w.code,w.day);
    }
    puts("PASS: city, CSV, cache, 30/5 cycle, interruption, glyphs, WMO codes and budget");
}
