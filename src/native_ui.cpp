#include "native_ui.h"
#include "native_service.h"
#include <cstdio>
extern "C" [[noreturn]] void ps3_native_stop();
extern "C" int ps3_native_ui_show_save(uint32_t position,uint32_t mode) {
    const int state=ps3_native_service_request_ui();
    if(state==1)return 0;
    std::fprintf(stderr,"[native-blocked] original UI service: %s position=%u mode=%u\n",
        state==2 ? "original view/resource presentation has not completed" :
                   "shared original system service is unavailable",position,mode);
    std::fflush(stderr);ps3_native_stop();
}
