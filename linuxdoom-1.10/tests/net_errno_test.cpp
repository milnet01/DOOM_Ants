// net_errno_test.cpp — DOOM-0756: an empty poll does not end a Windows netgame.
//
// PacketGet treated any recvfrom failure but EWOULDBLOCK as fatal. On mingw,
// EWOULDBLOCK is the CRT's 140 while Winsock reports 10035, so the first empty
// poll called I_Error. net_errno.h names which failures mean "no packet"; this
// holds both platforms' lists and checks PacketGet asks it.
#include <cerrno>

#include "../net_errno.h"
#include "scrape_util.h"

int main()
{
    // --- Windows: the codes WSAGetLastError returns. ---
    check(NetRecvNoPacketWinsock(10035) != 0, "WSAEWOULDBLOCK (an empty poll) is no packet");
    check(NetRecvNoPacketWinsock(10040) != 0, "WSAEMSGSIZE (an oversized datagram) is no packet");
    check(NetRecvNoPacketWinsock(10054) != 0, "WSAECONNRESET (a peer not up yet) is no packet");
    check(NetRecvNoPacketWinsock(140) == 0,
	  "mingw's CRT EWOULDBLOCK (140) is not a Winsock code and is not taken for one");
    check(NetRecvNoPacketWinsock(10038) == 0, "WSAENOTSOCK stays fatal");
    check(NetRecvNoPacketWinsock(10050) == 0, "WSAENETDOWN stays fatal");

    check(NetRecvSkippedWinsock(10040) != 0 && NetRecvSkippedWinsock(10054) != 0,
	  "an oversized datagram or a peer's refusal is skipped, not the end of the queue");
    check(NetRecvSkippedWinsock(10035) == 0, "an empty poll ends the queue");

    // --- POSIX: errno. ---
    check(NetRecvNoPacketPosix(EAGAIN) != 0, "EAGAIN is no packet");
    check(NetRecvNoPacketPosix(EWOULDBLOCK) != 0, "EWOULDBLOCK is no packet");
    check(NetRecvNoPacketPosix(EBADF) == 0, "EBADF stays fatal");
    check(NetRecvNoPacketPosix(ENOTSOCK) == 0, "ENOTSOCK stays fatal");

    // --- PacketGet asks net_errno.h, not a bare EWOULDBLOCK. ---
    {
	const std::string src = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/i_net.c"));
	std::string body;
	check(scrape_body_of(src, "PacketGet", &body), "i_net.c defines PacketGet");
	check(scrape_call_pos(body, "NET_RECV_NO_PACKET") != std::string::npos,
	      "PacketGet tests a failed recvfrom with NET_RECV_NO_PACKET");
	check(body.find("EWOULDBLOCK") == std::string::npos,
	      "PacketGet no longer compares against EWOULDBLOCK directly");
    }

    return check_summary("net_errno_test");
}
