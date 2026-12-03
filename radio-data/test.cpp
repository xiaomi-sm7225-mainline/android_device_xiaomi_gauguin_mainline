/*
 * Bring-up tool, using the HAL's code:
 *   radio-data-test call APN [4|6|46] [MUX]   start one data call and keep it
 *                                             up until killed (ip addr/route
 *                                             and ping -I by hand); default
 *                                             mux 1 = rmnet_data0, which the
 *                                             HAL uses for its first call
 *   radio-data-test attach                    print the LTE attach profile
 *   radio-data-test attach-type N             set only its PDP type (QMI:
 *                                             0 IPv4, 2 IPv6, 3 IPv4v6)
 */
#include <android-base/logging.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include "DataCall.h"

using namespace gauguin::data;

static volatile sig_atomic_t gStop;

static int attach() {
    Modem modem;
    auto p = modem.attachProfile();
    if (!p) return 1;
    printf("profile %d name '%s' APN '%s' PDP type %d auth %d user '%s'\n", p->index,
           p->name.c_str(), p->apn.c_str(), p->pdpType, p->auth, p->user.c_str());
    return 0;
}

static int call(int argc, char** argv) {
    CallParams p;
    p.apn = argc > 2 ? argv[2] : "";
    std::string fam = argc > 3 ? argv[3] : "4";
    int mux = argc > 4 ? atoi(argv[4]) : 1;
    p.ipv4 = fam.find('4') != std::string::npos;
    p.ipv6 = fam.find('6') != std::string::npos;

    Modem modem;
    Call call(modem, mux, mux);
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

int main(int argc, char** argv) {
    android::base::InitLogging(argv, android::base::StderrLogger);
    if (argc > 1 && !strcmp(argv[1], "attach")) return attach();
    if (argc > 2 && !strcmp(argv[1], "attach-type")) {
        Modem modem;
        if (!modem.setAttachPdpType(atoi(argv[2]))) return 1;
        return attach();
    }
    if (argc > 1 && !strcmp(argv[1], "call")) return call(argc, argv);
    fprintf(stderr, "usage: %s call APN [4|6|46] [MUX] | attach | attach-type N\n", argv[0]);
    return 2;
}
