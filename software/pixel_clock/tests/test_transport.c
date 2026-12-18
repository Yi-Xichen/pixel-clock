#define PC_TEST
#define main fw_entry
#include "../ap/ap_main.c"
#undef main
int main(void){
    assert(!pc_init());pc_timing mode={0};int voted=0;
    assert(!pc_vote(&voted));overruns=1;
    assert(!pc_scan(&mode) && frames==262 && retries==1 && !mask);
    matrix_clock(&panel,45240);
    assert(!pc_present(&mode) && frames==263);
    overruns=5;assert(pc_present(&mode)==-15 && frames==263 && !mask);
    freeze=1;assert(pc_present(&mode)==-10 && !mask);freeze=0;
    slow=1;assert(pc_present(&mode)==-11);slow=0;
    unsigned before=frames;
    assert(pc_demo(&mode,&voted)==-25 && !mask && pixels==4);
    assert(frames>=before+3 && !strcmp(pc_bad_stage,"send"));
    assert(!pc_release(&voted)&&!boost&&requests==releases);
    puts("Transport simulation passed");
}
