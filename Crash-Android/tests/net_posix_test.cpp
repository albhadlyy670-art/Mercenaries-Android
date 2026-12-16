// POSIX check of the UDP session layer (the Android / Linux port of net.cpp):
// two players on loopback find each other by probing the LAN port range, exchange state,
// and a room list browser can be opened and closed.
#include <chrono>
#include <cstdio>
#include <thread>

#include "../src/net.hpp"

using namespace cb2net;

static double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int main() {
    Session a, b;
    std::string err;
    SessionOptions oa;
    oa.room = "TESTROOM";
    oa.name = "Alice";
    if (!a.start(oa, err)) { std::printf("FAIL start A: %s\n", err.c_str()); return 1; }

    SessionOptions ob = oa;
    ob.name = "Bob";
    if (!b.start(ob, err)) { std::printf("FAIL start B: %s\n", err.c_str()); return 1; }

    const double t0 = nowSeconds();
    bool ok = false;
    while (nowSeconds() - t0 < 5.0) {
        const double t = nowSeconds();
        a.update(t);
        b.update(t);
        if (a.playerCount() == 2 && b.playerCount() == 2) { ok = true; break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::printf("%s: players A=%d B=%d after %.2fs\n", ok ? "PASS" : "FAIL", a.playerCount(), b.playerCount(), nowSeconds() - t0);

    RoomBrowser rb;
    const bool rbOk = rb.start("");
    std::printf("%s: room browser start\n", rbOk ? "PASS" : "FAIL");
    rb.update(nowSeconds());
    rb.close();
    a.close();
    b.close();
    return ok && rbOk ? 0 : 1;
}
