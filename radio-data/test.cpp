/*
 * Bring-up tool: starts one data call with the HAL's code and keeps it up
 * until killed, so the data path can be tested by hand
 * (ip addr/route on the rmnet link, ping -I).
 *   radio-data-test APN [4|6|46]
 */
#include <android-base/logging.h>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <unistd.h>

#include "DataCall.h"

using namespace gauguin::data;

static volatile sig_atomic_t gStop;

int main(int argc, char** argv) {
    android::base::InitLogging(argv, android::base::StderrLogger);
    CallParams p;
    p.apn = argc > 1 ? argv[1] : "";
    std::string fam = argc > 2 ? argv[2] : "4";
    p.ipv4 = fam.find('4') != std::string::npos;
    p.ipv6 = fam.find('6') != std::string::npos;

    Modem modem;
    Call call(modem, 1, 1);
    call.setLostHandler([](Call*) { gStop = 1; });
    int e, vt, vr;
    if (!call.start(p, &e, &vt, &vr)) {
        printf("FAILED: call end %d, verbose %d/%d\n", e, vt, vr);
        return 1;
    }
    for (auto s : {call.v4(), call.v6()}) {
        if (!s.up) continue;
        printf("%s %s/%d gw %s mtu %u dns", call.ifname().c_str(), s.address.address.c_str(),
               s.address.prefix, s.gateway.c_str(), s.mtu);
        for (auto& d : s.dns) printf(" %s", d.c_str());
        printf("\n");
    }
    fflush(stdout);
    signal(SIGINT, [](int) { gStop = 1; });
    signal(SIGTERM, [](int) { gStop = 1; });
    while (!gStop) pause();
    printf("stopping\n");
    call.stop();
    return 0;
}
