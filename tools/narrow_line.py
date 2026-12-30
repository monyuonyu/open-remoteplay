#!/usr/bin/env python3
"""細い回線のまねをする中継。手元の 127.0.0.1 で受け、PS5 との間に入る。
例: tools/narrow_line.py 192.0.2.10 --down 5000 --delay 25 --jitter 10 --loss 0.5
--down/--up は kbit/s（0 は無制限）、--queue は基地局などにたまる長さ（ms ぶん、あふれたら捨てる）、
--outage 10:1.5 は10秒ごとに1.5秒とぎれる。--plan "8 down=1500 delay=25; 16 loss=3; 24 off=1" は、最初の映像から数えた
その秒に条件を丸ごと入れ替える（off=1 は1秒だけ完全に止める）。
1秒ごとに、届いた量・通した量・たまっていた時間・捨てた数を標準エラーに出す。"""
import argparse, asyncio, heapq, random, sys, time

a = argparse.ArgumentParser()
a.add_argument("console")
a.add_argument("--down", type=float, default=0)
a.add_argument("--up", type=float, default=0)
a.add_argument("--delay", type=float, default=0, help="片道 ms")
a.add_argument("--jitter", type=float, default=0, help="片道に足す揺れの最大 ms（順番は変えない）")
a.add_argument("--loss", type=float, default=0, help="%%")
a.add_argument("--queue", type=float, default=200)
a.add_argument("--outage", default="")
a.add_argument("--mtu", type=int, default=0, help="IP の荷物がこれより大きければ捨てる（VPN など）")
a.add_argument("--plan", default="")
o = a.parse_args()
random.seed(1)
begin = time.monotonic()
plan = [(float(p.split()[0]), p.split()[1:]) for p in o.plan.split(";") if p.strip()]
stopped = 0.0  # この時刻まで何も通さない
every, gap = (float(x) for x in o.outage.split(":")) if o.outage else (0, 0)


class Line:
    """一方向。1つずつ順に、決まった速さで流れる。"""
    def __init__(self, name):
        self.name = name
        self.free = self.last = 0.0
        self.came = self.passed = self.dropped = 0
        self.wait = 0.0
        self.largest = 0

    def when(self, size, udp=True):
        now = time.monotonic()
        rate = o.down if self.name == "down" else o.up
        self.came += size
        self.largest = max(self.largest, size)
        if udp and o.mtu and size > o.mtu:
            self.dropped += 1
            return None
        start = max(now, self.free, stopped)
        if every and (now - begin) % every > every - gap and now - begin > gap:
            start = max(start, now + every - (now - begin) % every)
        if udp and ((start - now) * 1000 > o.queue or random.random() * 100 < o.loss):
            self.dropped += 1
            return None
        self.free = start + (size * 8 / (rate * 1000) if rate else 0)
        self.wait = max(self.wait, self.free - now)
        self.passed += size
        self.last = max(self.last, self.free + (o.delay + random.random() * o.jitter) / 1000)
        return self.last


down, up = Line("down"), Line("up")
due, count, bell = [], 0, None


def later(at, send, data):
    global count
    count += 1
    heapq.heappush(due, (at, count, send, data))
    bell.set()


async def deliver():
    while True:
        while due and due[0][0] <= time.monotonic():
            _, _, send, data = heapq.heappop(due)
            send(data)
        bell.clear()
        try:
            await asyncio.wait_for(bell.wait(), max(0, due[0][0] - time.monotonic()) if due else None)
        except asyncio.TimeoutError:
            pass


class Console(asyncio.DatagramProtocol):
    def __init__(self, reply):
        self.reply = reply

    def datagram_received(self, data, _):
        at = down.when(len(data) + 28)
        if at:
            later(at, self.reply, data)


class Client(asyncio.DatagramProtocol):
    def __init__(self, port):
        self.port, self.peers = port, {}

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, who):
        asyncio.ensure_future(self.forward(data, who))

    async def forward(self, data, who):
        if who not in self.peers:
            self.peers[who] = asyncio.ensure_future(asyncio.get_running_loop().create_datagram_endpoint(
                lambda: Console(lambda d: self.transport.sendto(d, who)), remote_addr=(o.console, self.port)))
        console, _ = await asyncio.shield(self.peers[who])
        at = up.when(len(data) + 28)
        if at:
            later(at, console.sendto, data)


async def tcp(reader, writer):
    # 開くのにも時間がかかる。前の接続の終わりを追い越すと PS5 が答えない。
    arrived = asyncio.Event()
    later(up.when(60, udp=False), lambda _: arrived.set(), b"")
    await arrived.wait()
    for left in range(20, 0, -1):  # 接続と接続のあいだは、PS5 が一瞬断ることがある
        try:
            there_r, there_w = await asyncio.open_connection(o.console, 9295)
            break
        except ConnectionRefusedError:
            if left == 1:
                return writer.close()
            await asyncio.sleep(.1)

    async def pump(line, r, w):
        while data := await r.read(4096):
            later(line.when(len(data) + 40, udp=False), lambda d: w.is_closing() or w.write(d), data)
        later(line.when(40, udp=False), lambda _: w.close(), b"")
    await asyncio.gather(pump(up, reader, there_w), pump(down, there_r, writer), return_exceptions=True)


async def follow():
    global stopped
    while down.passed < 100000:
        await asyncio.sleep(.05)
    first = time.monotonic()
    for at, changes in plan:
        await asyncio.sleep(max(0, first + at - time.monotonic()))
        o.down = o.up = o.delay = o.jitter = o.loss = 0
        for name, value in (c.split("=") for c in changes):
            if name == "off":
                stopped = time.monotonic() + float(value)
            else:
                setattr(o, name, float(value))
        print("条件", " ".join(changes) or "なし", file=sys.stderr, flush=True)


async def main():
    global bell
    bell = asyncio.Event()
    loop = asyncio.get_running_loop()
    await asyncio.start_server(tcp, "127.0.0.1", 9295)
    for port in (9296, 9297):
        await loop.create_datagram_endpoint(lambda p=port: Client(p), local_addr=("127.0.0.1", port))
    tasks = [asyncio.ensure_future(deliver()), asyncio.ensure_future(follow())]
    assert tasks
    print("中継しています", file=sys.stderr, flush=True)
    while True:
        await asyncio.sleep(1)
        if down.came:
            print(f"{time.time() % 1000:6.1f} 来た {down.came * 8e-6:5.1f} 通した {down.passed * 8e-6:5.1f} Mbps"
                  f"  待ち最大 {down.wait * 1000:4.0f} ms  捨てた {down.dropped:4d}  上り {up.passed * 8e-3:4.0f} kbps  最大 {down.largest} バイト",
                  file=sys.stderr, flush=True)
        for line in (down, up):
            line.came = line.passed = line.dropped = 0
            line.wait = 0.0

try:
    asyncio.run(main())
except KeyboardInterrupt:
    pass
