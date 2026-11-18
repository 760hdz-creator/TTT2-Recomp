// Linux: Winsock on BSD sockets. SOCKET is an fd; WSAGetLastError() maps errno to WSAE* codes.
#pragma once
#include <windows.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define SD_RECEIVE SHUT_RD
#define SD_SEND SHUT_WR
#define SD_BOTH SHUT_RDWR
// Windows only; ignored here (Linux has no exclusive-address mode distinct from the default).
#define SO_EXCLUSIVEADDRUSE (-5)
#define SIO_UDP_CONNRESET 0x9800000C
typedef struct WSAData { WORD wVersion, wHighVersion; char szDescription[257]; char szSystemStatus[129]; } WSADATA, *LPWSADATA;
typedef struct pollfd WSAPOLLFD;
#define MAKEWORD(a, b) (WORD((BYTE(a)) | (WORD(BYTE(b)) << 8)))
#define WSAEINTR 10004
#define WSAEBADF 10009
#define WSAEACCES 10013
#define WSAEFAULT 10014
#define WSAEINVAL 10022
#define WSAEMFILE 10024
#define WSAEWOULDBLOCK 10035
#define WSAEINPROGRESS 10036
#define WSAEALREADY 10037
#define WSAENOTSOCK 10038
#define WSAEDESTADDRREQ 10039
#define WSAEMSGSIZE 10040
#define WSAEPROTOTYPE 10041
#define WSAENOPROTOOPT 10042
#define WSAEPROTONOSUPPORT 10043
#define WSAEOPNOTSUPP 10045
#define WSAEAFNOSUPPORT 10047
#define WSAEADDRINUSE 10048
#define WSAEADDRNOTAVAIL 10049
#define WSAENETDOWN 10050
#define WSAENETUNREACH 10051
#define WSAENETRESET 10052
#define WSAECONNABORTED 10053
#define WSAECONNRESET 10054
#define WSAENOBUFS 10055
#define WSAEISCONN 10056
#define WSAENOTCONN 10057
#define WSAESHUTDOWN 10058
#define WSAETIMEDOUT 10060
#define WSAECONNREFUSED 10061
#define WSAEHOSTDOWN 10064
#define WSAEHOSTUNREACH 10065
#define WSANOTINITIALISED 10093
inline int WSAStartup(WORD, WSADATA* data) { if (data) { std::memset(data, 0, sizeof(*data)); data->wVersion = 0x0202; } return 0; }
inline int WSACleanup() { return 0; }
int WSAGetLastError();
void WSASetLastError(int error);
inline int closesocket(SOCKET s) { return close(s); }
inline int ioctlsocket(SOCKET s, long command, unsigned long* argument)
{
    if (command == long(FIONBIO))
    {
        const int flags = fcntl(s, F_GETFL, 0);
        if (flags < 0) return SOCKET_ERROR;
        return fcntl(s, F_SETFL, *argument ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK)) < 0 ? SOCKET_ERROR : 0;
    }
    int value = 0;
    if (ioctl(s, command, &value) < 0) return SOCKET_ERROR;
    *argument = (unsigned long)value;
    return 0;
}
// SIO_UDP_CONNRESET: Linux UDP sockets never report a peer's ICMP port-unreachable on recvfrom
// unless IP_RECVERR is set, which is what turning it off asks for. Nothing to do.
inline int WSAIoctl(SOCKET, DWORD, void*, DWORD, void*, DWORD, DWORD* returned, void*, void*)
{ if (returned) *returned = 0; return 0; }
inline int WSAPoll(WSAPOLLFD* fds, unsigned long count, int timeout) { return poll(fds, count, timeout); }
// Winsock's int lengths.
inline int recvfrom(SOCKET s, char* buffer, int size, int flags, sockaddr* from, int* fromLength)
{
    socklen_t length = fromLength ? socklen_t(*fromLength) : 0;
    const ssize_t n = ::recvfrom(s, buffer, size_t(size), flags, from, fromLength ? &length : nullptr);
    if (fromLength) *fromLength = int(length);
    return int(n);
}
inline int getsockopt(SOCKET s, int level, int name, char* value, int* length)
{
    socklen_t l = length ? socklen_t(*length) : 0;
    const int r = ::getsockopt(s, level, name, value, length ? &l : nullptr);
    if (length) *length = int(l);
    return r;
}
inline int getsockname(SOCKET s, sockaddr* address, int* length)
{
    socklen_t l = socklen_t(*length);
    const int r = ::getsockname(s, address, &l);
    *length = int(l);
    return r;
}
inline int getpeername(SOCKET s, sockaddr* address, int* length)
{
    socklen_t l = socklen_t(*length);
    const int r = ::getpeername(s, address, &l);
    *length = int(l);
    return r;
}
inline SOCKET accept(SOCKET s, sockaddr* address, int* length)
{
    socklen_t l = length ? socklen_t(*length) : 0;
    const SOCKET r = ::accept(s, address, length ? &l : nullptr);
    if (length) *length = int(l);
    return r;
}
