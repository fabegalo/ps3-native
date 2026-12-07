#include "zcull_cases.h"
#include "colour_initial_cases.h"
#include <stdio.h>

static unsigned reports,binds,unbounds,draws,formats;
static int bad,reject_bind,reject_report;
static unsigned colours;
static int reject_colour;
static unsigned partial_reports,partial_binds;
static int reject_partial;
static int partial_bind(uint32_t index,uint32_t offset,uint32_t start) {
    if(index!=partial_binds || offset!=0x1100000u+index*0x10000u || start) bad=1;
    ++partial_binds;return 1;
}
static int partial_read(const char* name,uint32_t type,uint32_t expected) {
    static const uint32_t counts[]={4096,0,1024,0,256,0,1024,0};
    if(!name || strncmp(name,"partial_alias_",14) || partial_reports>=40 ||
       type!=partial_reports%5+1 || expected!=counts[partial_reports/5]) bad=1;
    ++partial_reports;return !(reject_partial && partial_reports==3);
}
static int observe_colour(unsigned seed,unsigned compression,unsigned cleared) {
    if (seed != colours / 4 || compression != ((colours / 2) % 2 ? 7u : 0u) || cleared != colours % 2) bad = 1;
    ++colours; return !(reject_colour && colours == 3);
}
static void emit(uint32_t method,uint32_t value) {
    if(method==0x1808 && value==8) ++draws;
    if(method==0x208) formats|=1u<<((value>>12)&15);
}
static int bind(uint32_t index,uint32_t offset,uint32_t start) {
    static const unsigned order[]={0,4,0,4,4,0};
    if(binds>=6 || index!=order[binds] || offset!=0x1100000 || start!=(index?0x5000u:0u)) bad=1;
    ++binds;return !(reject_bind && binds==3);
}
static int unbind(uint32_t index) {
    if(index!=unbounds%8) bad=1;
    ++unbounds;return 1;
}
static int read_report(const char* name,uint32_t type,uint32_t expected) {
    if(!name || !*name || type!=reports%5+1 || expected!=UINT32_MAX) bad=1;
    ++reports;return !(reject_report && reports==3);
}
static void reset(void) { reports=binds=unbounds=draws=formats=0;bad=reject_bind=reject_report=0; }
int main(void) {
    if (!colour_initial_cases(observe_colour) || bad || colours != 8) return 4;
    colours = 0; reject_colour = 1;
    if (colour_initial_cases(observe_colour) || bad || colours != 3) return 5;
    puts("Colour initial probe protocol: eight zero/asymmetric, compression 0/7 and GPU-clear observations; observer failure stops; no initial-pixel oracle");
    if(!zcull_priority_cases(emit,read_report,bind,unbind,0x1000000) || bad ||
       reports!=80 || binds!=6 || unbounds!=32 || draws!=16 || formats!=0x11) return 1;
    reset();reject_bind=1;
    if(zcull_priority_cases(emit,read_report,bind,unbind,0x1000000) || bad || reports!=40 || draws!=8) return 2;
    reset();reject_report=1;
    if(zcull_priority_cases(emit,read_report,bind,unbind,0x1000000) || bad || reports!=3 || draws!=1) return 3;
    puts("ZCULL identity probe protocol: isolated baselines, reversed binds, AA0/AA4 views, 80 observations without result oracles, bind/report failures stop");
    reset();
    if(!zcull_partial_cases(emit,partial_read,partial_bind,0x1000000) || bad ||
       partial_reports!=40 || partial_binds!=2 || draws!=8) return 6;
    partial_reports=partial_binds=0;reject_partial=1;reset();
    if(zcull_partial_cases(emit,partial_read,partial_bind,0x1000000) || bad ||
       partial_reports!=3 || partial_binds!=2 || draws!=1) return 7;
    puts("ZCULL partial alias protocol: four region switches, 64/32/16/32 scissors, forty observations, transport failure stops");
    return 0;
}
