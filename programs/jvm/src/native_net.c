// There is no network and there are no other programs: the library learns so in the words of Linux.
#include "native.h"
#include "heap.h"
#include <string.h>

static NativeResult no(NativeCall *c) { return return_int(c, 0); }
static NativeResult unreachable(NativeCall *c) { return vm_throw(c->thread, "java/net/SocketException", "Network is unreachable"); }
static NativeResult no_pipe(NativeCall *c) { return vm_throw(c->thread, "java/io/IOException", "Function not implemented"); }
static NativeResult own_name(NativeCall *c) { Ref s = string_new("localhost"); return s ? return_int(c, s) : throw_memory(c->thread); }
static NativeResult lookup(NativeCall *c) {             // knows one name
    static const char *const v4 = "java/net/Inet4Address";
    char name[300] = "";
    if (!c->args[1]) return vm_throw(c->thread, "java/lang/NullPointerException", "host is null");
    if (c->keep[1]) return return_int(c, c->keep[1]);
    string_utf8(c->args[1], name, sizeof name);
    if (strcmp(name, "localhost")) return vm_throwf(c->thread, "java/net/UnknownHostException", "%s: Name or service not known", name);
    Ref cls = class_find(sym(v4), 0);
    if (!class_ready(c->thread, cls)) return NAT_CALL;
    if (!(c->keep[0] = heap_object(cls)) || !(c->keep[1] = heap_array(class_array_of(class_find(sym("java/net/InetAddress"), 0)), 1))) return throw_memory(c->thread);
    heap_store(c->keep[1], 12, c->keep[0]);
    uint32_t args[3] = {c->keep[0], c->args[1], 0x7f000001};
    frame_push(c->thread, method_named(cls, "<init>", "(Ljava/lang/String;I)V"), args);
    return NAT_CALL;
}
static NativeResult no_name(NativeCall *c) { return vm_throw(c->thread, "java/net/UnknownHostException", NULL); }
static NativeResult environment(NativeCall *c) { Ref a = heap_array(class_find(sym("[[B"), 0), 0); return a ? return_int(c, a) : throw_memory(c->thread); }
static NativeResult no_program(NativeCall *c) { return vm_throw(c->thread, "java/io/IOException", "error=2, No such file or directory"); }

#define ADDRESSES(cls) {cls, "getLocalHostName", NULL, own_name}, {cls, "lookupAllHostAddr", NULL, lookup}, {cls, "getHostByAddr", NULL, no_name}, {cls, "isReachable0", NULL, no}
static const NativeEntry table[] = {
    {"java/net/InetAddress", "init", NULL, native_nothing}, {"java/net/Inet4Address", "init", NULL, native_nothing}, {"java/net/Inet6Address", "init", NULL, native_nothing},
    {"java/net/InetAddressImplFactory", "isIPv6Supported", NULL, no}, ADDRESSES("java/net/Inet4AddressImpl"), ADDRESSES("java/net/Inet6AddressImpl"),
    {"java/net/PlainSocketImpl", "initProto", NULL, native_nothing}, {"java/net/PlainSocketImpl", "socketCreate", NULL, unreachable}, {"java/net/PlainSocketImpl", "socketClose0", NULL, native_nothing},
    {"java/net/SocketInputStream", "init", NULL, native_nothing}, {"java/net/SocketOutputStream", "init", NULL, native_nothing},
    {"java/net/PlainDatagramSocketImpl", "init", NULL, native_nothing}, {"java/net/PlainDatagramSocketImpl", "datagramSocketCreate", NULL, unreachable}, {"java/net/PlainDatagramSocketImpl", "datagramSocketClose", NULL, native_nothing},
    {"java/net/NetworkInterface", "init", NULL, native_nothing}, {"java/net/NetworkInterface", "getAll", NULL, no}, {"java/net/NetworkInterface", "getByName0", NULL, no}, {"java/net/NetworkInterface", "getByIndex0", NULL, no}, {"java/net/NetworkInterface", "getByInetAddress0", NULL, no},
    {"sun/net/spi/DefaultProxySelector", "init", NULL, no}, {"sun/net/ExtendedOptionsImpl", "init", NULL, native_nothing}, {"sun/net/ExtendedOptionsImpl", "flowSupported", NULL, no}, {"sun/net/ExtendedOptionsImpl", "keepAliveOptionsSupported", NULL, no},
    {"sun/nio/ch/Net", "isIPv6Available0", NULL, no}, {"sun/nio/ch/Net", "isExclusiveBindAvailable", NULL, no}, {"sun/nio/ch/Net", "canIPv6SocketJoinIPv4Group0", NULL, no}, {"sun/nio/ch/Net", "canJoin6WithIPv4Group0", NULL, no}, {"sun/nio/ch/Net", "socket0", NULL, unreachable},
    {"sun/nio/ch/Net", "pollinValue", NULL, no}, {"sun/nio/ch/Net", "polloutValue", NULL, no}, {"sun/nio/ch/Net", "pollerrValue", NULL, no}, {"sun/nio/ch/Net", "pollhupValue", NULL, no}, {"sun/nio/ch/Net", "pollnvalValue", NULL, no}, {"sun/nio/ch/Net", "pollconnValue", NULL, no},
    {"sun/nio/ch/IOUtil", "makePipe", NULL, no_pipe},
    {"java/lang/ProcessEnvironment", "environ", NULL, environment}, {"java/lang/UNIXProcess", "init", NULL, native_nothing}, {"java/lang/UNIXProcess", "forkAndExec", NULL, no_program},
};
void native_net_start(void) { native_table(table, sizeof table / sizeof *table); }
