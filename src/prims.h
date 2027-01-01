/* For the files with primitives. A primitive gets the receiver and arguments, and
 * either sets *result and returns true, or returns FAIL("why"). It must check every argument. */
#ifndef MST_PRIMS_H
#define MST_PRIMS_H

#include "vm.h"

#define FAIL(why) return (vm->prim_error = (why), false)
#define RAISE(kind, why) return (vm->prim_error = (why), vm->prim_kind = (kind), false)
#define ANSWER(x) return (*result = (x), true)

#define NET_PRIM(name) bool name(VM *vm, const oop *args, oop *result)
/* prims_net.c */
NET_PRIM(p_socketOpen);
NET_PRIM(p_socketAccept);
NET_PRIM(p_socketState);
NET_PRIM(p_socketRead);
NET_PRIM(p_socketWrite);
NET_PRIM(p_socketReceive);
NET_PRIM(p_socketSend);
NET_PRIM(p_socketEnds);
NET_PRIM(p_socketClose);
NET_PRIM(p_wifiMode);
NET_PRIM(p_wifiJoin);
NET_PRIM(p_wifiHost);
NET_PRIM(p_wifiFixAddress);
NET_PRIM(p_wifiLeave);
NET_PRIM(p_wifiChannel);
NET_PRIM(p_wifiState);
NET_PRIM(p_wifiProblem);
NET_PRIM(p_wifiAddresses);
NET_PRIM(p_wifiScan);
NET_PRIM(p_wifiFound);
NET_PRIM(p_espNowStart);
NET_PRIM(p_espNowPeer);
NET_PRIM(p_espNowSend);
NET_PRIM(p_espNowSent);
NET_PRIM(p_espNowReceive);
NET_PRIM(p_bleStart);
NET_PRIM(p_bleStop);
NET_PRIM(p_bleNext);
NET_PRIM(p_bleAddress);
NET_PRIM(p_bleAdvertise);
NET_PRIM(p_bleScan);
NET_PRIM(p_bleConnect);
NET_PRIM(p_bleDisconnect);
NET_PRIM(p_bleSet);
NET_PRIM(p_bleNotify);
NET_PRIM(p_bleAsk);
NET_PRIM(p_bleRoom);

#define PRIM_DRAW(name) bool name(VM *vm, const oop *args, oop *result)
/* prims_draw.c */
PRIM_DRAW(p_drawRectangle);
PRIM_DRAW(p_drawLine);
PRIM_DRAW(p_drawRing);
PRIM_DRAW(p_drawTriangle);
PRIM_DRAW(p_drawGradient);
PRIM_DRAW(p_drawJpeg);
PRIM_DRAW(p_drawText);
PRIM_DRAW(p_widthOfText);
PRIM_DRAW(p_drawCanvas);

#endif
