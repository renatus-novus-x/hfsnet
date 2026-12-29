[English](README.en.md) | [日本語](README.md)

# <img src="assets/icons/hfsnet_header.png" width="48" align="middle" alt="hfsnet icon"> hfsnet - an inetd.x-compatible driver over HFS

inetd.x-compatible TCP/IP driver for Human68k over HFS (Host File Systems)

[![GUI host (macOS)](https://github.com/renatus-novus-x/hfsnet/actions/workflows/gui-macos.yml/badge.svg)](https://github.com/renatus-novus-x/hfsnet/actions/workflows/gui-macos.yml)
[![GUI host (Ubuntu)](https://github.com/renatus-novus-x/hfsnet/actions/workflows/gui-ubuntu.yml/badge.svg)](https://github.com/renatus-novus-x/hfsnet/actions/workflows/gui-ubuntu.yml)
[![GUI host (Windows)](https://github.com/renatus-novus-x/hfsnet/actions/workflows/gui-windows.yml/badge.svg)](https://github.com/renatus-novus-x/hfsnet/actions/workflows/gui-windows.yml)

## What is this?

hfsnet is a driver that brings TCP/IP networking to the X68000 /
Human68k. Using only the host file system feature (such as XEiJ's **HFS**, WebX68k's **HostFS**, ix68k's **HOSTDRV**, or MPX68K's **Shared Folder**),
it provides a Keisoku Giken **inetd.x-compatible
API** (the TCP/IP driver calling convention, the so-called TI entry).
For XEiJ, WebX68k, ix68k, and MPX68K, there is currently no other way
to connect to a network without additional hardware.

Existing communication applications that use the inetd.x-compatible
API then just work:

- Fetch web pages with `httpclient.x` or WebXpressionPlus
- Transfer files with `ftp.x`, log in remotely with `telnet.x`
- Set the clock with `sntp.x`, check reachability with `ping.x`,
  measure throughput with `iperf.x`
- Send and receive over TCP / UDP with `nc.x` (netcat-x68k)

The mechanism is simple: a resident driver on the Human68k side, `hfsnet.x`,
translates TI calls from applications into file exchanges inside the
shared folder, and an application on the host operates the real
sockets. No emulator-specific features are used — only ordinary file
reads and writes. The same mechanism therefore also works on real
hardware, as long as there is a folder both sides can read and write,
such as XM6 TypeG's **Windrv**, MPX68K's **Shared Folder (WindrvXM)**,
or the X68000Z's file sharing feature.

![How hfsnet works](assets/overview.en.png)

## In action

All of these were recorded with XEiJ and the GUI host (click an image to
view it at full size).

| ping.x running (left: guest, right: host side; pinging www.google.com and receiving replies) |
| :--- |
| <a href="media/ping-host.gif"><img src="media/ping-host.gif" width="800" height="352" alt="ping.x running"></a> |

| httpclient.x running (left: guest, right: the GUI host) |
| :--- |
| <a href="media/httpclient-host.gif"><img src="media/httpclient-host.gif" width="800" height="450" alt="httpclient.x with the host side"></a> |

| iperf.x in client mode (left: guest, right: host side) |
| :--- |
| <a href="media/iperf-client.gif"><img src="media/iperf-client.gif" width="800" height="450" alt="iperf.x in client mode"></a> |

| iperf.x in server mode (left: guest, right: host side; played at 2x speed) |
| :--- |
| <a href="media/iperf-server.gif"><img src="media/iperf-server.gif" width="800" height="450" alt="iperf.x in server mode"></a> |

| sntp.x running (left: guest, right: host side; fetching the time from an SNTP server over UDP) |
| :--- |
| <a href="media/sntp-host.gif"><img src="media/sntp-host.gif" width="800" height="450" alt="sntp.x running"></a> |

| telnet.x running (left: guest, right: host side; the TCPPACK telnet client connecting to a test server, exchanging echoes, and disconnecting) |
| :--- |
| <a href="media/telnet-host.gif"><img src="media/telnet-host.gif" width="800" height="450" alt="telnet.x running"></a> |

| WebXpressionPlus running (left: guest, right: host side; a web browser fetching and displaying a test page, then following a link to a second page) |
| :--- |
| <a href="media/webxpression-host.gif"><img src="media/webxpression-host.gif" width="800" height="450" alt="WebXpressionPlus running"></a> |

| nc.x running (left: guest, right: host side; netcat-x68k connecting to an echo server, exchanging data, then exiting back to the prompt when the peer disconnects) |
| :--- |
| <a href="media/nc-host.gif"><img src="media/nc-host.gif" width="800" height="450" alt="nc.x running"></a> |

| WebXpression Plus opening Yahoo! JAPAN over HTTPS (left: guest, right: host; fetched from the real network through a TLS socket) |
| :--- |
| <a href="media/webxpression-yahoo.gif"><img src="media/webxpression-yahoo.gif" width="800" height="382" alt="WebXpression Plus opening Yahoo! JAPAN"></a> |

## Getting started

These steps are for XEiJ or WebX68k first. You need:

- A PC running XEiJ or WebX68k (Windows / macOS / Linux)
- A shared folder that both the guest and the host can read and write
  (writes must reach the real file when the file is closed)

Steps:

1. Download the ZIP for your OS (Windows / Linux / macOS) from
   [Releases](https://github.com/renatus-novus-x/hfsnet/releases)
   and extract it
2. Start the host-side application (either the GUI host or the Python host — only one of them)
   - GUI host (recommended): launch `hfsnet-host`
     (`hfsnet-host.app` on macOS), select the shared folder the
     emulator uses (the HFS folder for XEiJ, the HostFS folder for
     WebX68k), and press Start. On macOS the first launch is blocked
     as coming from an unidentified developer; right-click the app
     and choose Open to allow it (only needed once)
   - Python host: `python3 hfsnethost.py <path to the shared folder>`
     (Python 3, standard library only. It does not handle ICMP,
     so use the GUI host if you want ping.x)
3. Load the driver on the guest (give the folder's guest-side path):
   `hfsnet.x C:\HFSNET`
4. Applications that use an inetd.x-compatible API (such as
   httpclient.x, which uses elf2x68k's libsocket) can then
   communicate as-is

The driver can also be removed without rebooting. Give `/r` instead
of the folder (`-r` works too):

`hfsnet.x /r`

- On success it prints `hfsnet: removed.`
- If the driver is not resident it prints `hfsnet: not installed.`
  (this is not an error)
- If any socket is still in use it refuses, printing
  `hfsnet: cannot remove: N socket(s) in use.`
- Do not remove the driver while a network application is running
  (an application may have cached the driver's entry point)

To use hfsnet on MPX68K, choose the shared folder with
HDD → Shared Folder → Choose Folder… and turn on Allow Writing.
On the guest side, `CONFIG.SYS` needs a `DEVICE = WindrvXM.SYS` line
(`WindrvXM.SYS` is not included with MPX68K).

### Host polling interval (optional)

The host application checks for request files from the guest every
10 ms by default. A shorter interval makes the guest respond faster,
at the cost of higher CPU usage on the host.

- GUI version: use the "Poll interval (ms)" field in the window
  (the setting is saved). You can also pass `--poll <ms>` at startup
- Python version: `python3 hfsnethost.py <shared folder path> <ms>`

![Polling interval vs. throughput and idle CPU](compat-check/poll-graph.en.png)

Throughput and CPU measurements for each interval, taken with iperf
on XEiJ, are recorded in [POLL-BENCH.en.md](compat-check/POLL-BENCH.en.md).

### Verified environments

On each of XEiJ (HFS), XM6 TypeG (Windrv), and WebX68k (HostFS), the
following have been verified: HTTP fetching with httpclient.x, iperf
in client and server modes, SNTP time fetching with sntp.x (UDP),
full telnet.x and telnet.x beta3 sessions, nc.x over TCP (client and
listening) and UDP, and WebXpressionPlus fetching and displaying
plain HTTP pages.

On real hardware, both an X68000Z and an X68000Z XVI "X EMULATER"
combined with x68kzremotedrv (a remote drive service using a
Raspberry Pi Pico W), and the X68000Z XVI's built-in Windows file
sharing feature, have been verified with HTTP fetching by
httpclient.x (including name resolution) and SNTP time fetching by
sntp.x. A throughput report for iperf measured on real hardware
(X68000Z XVI) is available in
[compat-check/IPERF-REPORT.en.md](compat-check/IPERF-REPORT.en.md).

hfsnet also works on ix68k, which has no Ethernet functionality, over
the HOSTDRV shared folder. httpclient.x, iperf.x, and WebXpression
Plus have been verified (iperf client at 0.77 Mb/s).

hfsnet also works on MPX68K, an emulator for macOS, over its Shared
Folder (WindrvXM). HTTPS fetching with httpsget.x has been verified.

## Known limitations

- Latency: every TI call becomes a file round trip, so applications that
  repeat small reads and writes will be slow. RECV waits up to 300 ms on
  the host side before answering "no data", which keeps useless round
  trips down
- Resident memory: the driver keeps its whole image resident
- Loading the driver twice is detected via the existing TCP/IP driver
  search and stopped
- ftp.x (TCPPACK) can connect, log in, list directories, and quit, but
  a get whose destination is a filesystem-driver-type drive such as
  HFS fails: before saving, ftp.x issues _FATCHK (a DOS call that
  walks the FAT cluster chain), which cannot pass on this kind of
  drive. On XEiJ, XM6 TypeG, and WebX68k, choosing a real drive
  such as a floppy or a hard disk as the destination lets the get
  succeed
- The displays of ifconfig.x / netstat.x / inetdconf.x / arp.x
  (TCPPACK) work. However, what a guest-side setting means here is
  fundamentally different from a setting on a real X68000 setup
  (explained in the next section)

### About guest-side settings

In the original TCPPACK setup, the whole TCP/IP stack lives in
the driver (inetd.x) inside the X68000, and an Ethernet driver
drives the real network card. In that setup, the IP address and
netmask assigned to an interface with ifconfig.x, and the
default router and DNS servers set with inetdconf.x, directly
decide how communication behaves.

In hfsnet, the stack lives in the host application, and the
guest driver only relays the applications' requests to the
host. So even if you set an address, a netmask, a default
router, or DNS servers on the guest side with ifconfig.x or
inetdconf.x, those values are only kept so the management
tools can display and read them back; they do not affect the
actual communication. For example, changing the address of
hf0 does not change the source address of your traffic, which
stays the host's, and name resolution is done by the host
using the host's own settings.

To change anything that affects communication, look at the
host side (the PC's network settings and the host
application's environment).

The interface names are hf0 for the hfsnet port and lp0 for
loopback (traffic addressed to the machine itself).

The per-option support of the four management tools
(ifconfig.x / netstat.x / inetdconf.x / arp.x) is collected
in [management tool support in detail
(docs/MANAGEMENT.en.md)](docs/MANAGEMENT.en.md).

## How it works / technical details

- Human68k side: a resident driver, `hfsnet.x` (built with elf2x68k). It
  translates TI calls from applications into request/response file
  exchanges inside the shared folder
- Host side: the GUI application `hfsnet-host`, or the console app
  `hfsnethost.py` (Python 3, standard library only). It watches the
  request file, operates real TCP sockets, and writes the results
  into the response file

Receive notification is done by polling — the driver periodically
re-opens the response file — rather than by interrupts (blocking
calls wait in a loop inside the driver).

The file protocol specification, the list of TI functions the driver
implements, and build instructions are in the
[technical details (docs/TECHNICAL.en.md)](docs/TECHNICAL.en.md).

## Acknowledgments

The TLS socket feature (SOCK_STREAM_TLS) follows the mechanism
used by "WiFi+PCM Pileder for PilederX" by yunkya2; hfsnet
implements the same convention. The feature is described on the
project page: https://github.com/yunkya2/pilederx_wifipcm

The applications verified to work with it — httpsget, wget-x68k,
WebXpression Plus and netcat-x68k — are also by yunkya2.
Thank you.

This project was developed with Muse, Meta's personal AI agent (builds, emulator verification, and documentation).

If you are interested in a personal agent, you can try Muse here: https://muse.ai/join (enter the code **RARMB6** in Settings within 48 hours of joining, and both you and I receive bonus tokens)

## Licenses

The licenses of the libraries and the font used by the GUI host
are collected in THIRD-PARTY-NOTICES.txt and the licenses/
folder of the distribution.
