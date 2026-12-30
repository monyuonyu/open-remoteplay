# How PS5 remote play works

What happens between pressing "play" and seeing your PS5 on another screen, step by step. If you
don't program, the first lines of each section are enough; if you do, the tables are for you.
[日本語](ja.md)

> **Who worked this out.** The protocol was reverse engineered by the people behind
> [Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki), [chiaki-ng](https://github.com/streetpea/chiaki-ng)
> and others. We read their work and wrote a client from scratch. What's marked 🔬 we measured
> ourselves, on one PS5 (system 14.42) and one Fire TV Stick (Vega OS 2.1), so it may differ
> elsewhere. None of this is official documentation from Sony.

## The whole of it

```mermaid
sequenceDiagram
    participant C as App
    participant P as PS5
    C->>P: Anyone there? (UDP 9302)
    P-->>C: A PS5, and I'm on
    Note over C,P: Only the first time: registering
    C->>P: Let me in, here's the number on your screen (TCP 9295)
    P-->>C: Use these keys from now on
    Note over C,P: Every time you play
    C->>P: I have the keys (TCP 9295)
    P-->>C: A control connection
    C->>P: And a stream, please (UDP 9296)
    P-->>C: They agree on a secret
    loop 60 times a second
        P-->>C: Pictures and sound
        C->>P: Buttons and sticks
    end
```

## 1. Finding it

The app calls out to everyone at home and waits for an answer. A PS5 in rest mode can answer too,
depending on its settings.

| What | To | Contents |
|---|---|---|
| Search | UDP 9302 | `SRCH * HTTP/1.1` and `device-discovery-protocol-version:00030010` |
| Answer | | `HTTP/1.1 200` when on, `620` when resting; its name, ID and type |
| Wake up | UDP 9302 | `WAKEUP * HTTP/1.1` with the registration key, as a decimal `user-credential` |

🔬 **If nothing answers, suspect your own firewall.** After calling out to everyone, it can't tell that
the PS5 answering is someone you spoke to, and may drop the reply. Asking each address gets through.

## 2. Registering

The eight-digit number on the console's screen proves you're allowed. It's needed once.

1. Send `SRC3` to UDP 9295. Only a console showing its number answers, with `RES3`.
2. Send the number of your PSN account, encrypted, to `/sie/ps5/rp/sess/rgst` on TCP 9295. The eight
   digits are part of the encryption key, so without them it comes out wrong.
3. The console returns two keys for later, `PS5-RegistKey` and `RP-Key`.

With those two keys, anyone on the network can use that console. Treat them like a spare house key.

## 3. Connecting

There are two connections: control over TCP, and the stream over UDP.

**Control (TCP 9295).** `/sie/ps5/rp/sess/init` returns a nonce. That and the registration key make the
encryption for `/sie/ps5/rp/sess/ctrl`, which then carries "still there?" messages and commands such as
going to rest mode.

**Stream (UDP 9296).** This is "Takion", a protocol much like the SCTP standard.

```mermaid
sequenceDiagram
    participant C as App
    participant P as PS5
    C->>P: INIT
    P-->>C: INIT ACK, with a cookie
    C->>P: COOKIE, the same one
    P-->>C: COOKIE ACK
    C->>P: BIG: the quality we'd like, and a public key
    P-->>C: BANG: the console's public key
    Note over C,P: Encrypted from here on
    P-->>C: STREAMINFO: formats of video and sound
```

Exchanging public keys (ECDH on secp256k1) gives both sides a secret that never travels, so someone
listening in can't read the stream.

| For | How |
|---|---|
| Control messages | AES-128-CFB, with an IV made from each message's number |
| Video, sound, input | XOR with a long key stream made with AES-128; each packet says how far along it is |
| Spotting changes | Four bytes of an AES-128-GCM tag, with a new key every 45,000 bytes |

## 4. Receiving pictures

A picture is too large for one packet, so it comes in pieces, which can arrive out of order or not at all.

**Lost pieces can be worked out.** The console adds spare packets computed from the others. Send three
numbers and their sum, and any one of them can go missing. (Really it's a Reed-Solomon code over GF(2⁸)
with a Cauchy matrix: as many packets can be lost as there are spares.)

**When the spares aren't enough**, the app reports which picture was damaged.

🔬 We compared two ways to go on:

| Way | Picture stands still for |
|---|---|
| Wait for a complete new picture, a keyframe | about 37 pictures (0.6 s) |
| Use what the console sends next, built on an older picture that did arrive | **about 2 pictures (0.03 s)** |

## 5. Sending input

Buttons are sent as changes, and sticks as positions.

- **Buttons.** Events such as "cross pressed" or "L2 half way" are numbered, and each packet repeats the
  last few, so the next packet makes up for a lost one. The final packet is sent a few more times:
  losing "released" would leave the button held down.
- **Sticks** are sent as soon as they move, and five times a second when they don't.

## 6. Connecting from away

A router at home turns away whatever comes unasked. So Sony's servers (PSN) introduce the two sides, and
**both send to each other at the same time**: a router lets in answers from an address that something was
sent to before. After the introduction, pictures and input go directly, not through Sony.

```mermaid
sequenceDiagram
    participant C as App
    participant S as PSN
    participant P as PS5
    C->>S: Make a room, and call my PS5
    S->>P: You're wanted
    P-->>S: Here I am, at these addresses
    S-->>C: The console's addresses
    C->>S: Here are mine
    S-->>P: The app's addresses
    par at the same time
        C->>P: Knock
    and
        P->>C: Knock
    end
    C->>P: Register, and open the control connection (first path)
    Note over C,P: The same once more, for the pictures (second path)
    P-->>C: Pictures and sound
```

What's different from home:

| | At home | From away |
|---|---|---|
| Finding it | asking it directly | having PSN call it |
| Registering | once, with a number of eight digits | every time, with random numbers passed on by PSN instead |
| Control connection | TCP | numbered packets over UDP, sent again when lost |
| Before the pictures | nothing | saying "switching to the stream", and waiting for the answer |

🔬 Where we got stuck, each time until it was put right:

- Signing in has to include a number for the device (`duid`). Without it, PSN's notifications turned us away.
- Announcing the path takes the console's address **and which of our own it will be talking to**. With that
  left empty the console accepts the path, but never says a word on it.
- The console repeats its offers. Taking an old one for that of the second path, we knocked in vain.
- Knocking only once the console has said that it got our addresses. Starting earlier, none of five tries
  from a mobile network got through.
- Leaving without a goodbye kept the console "in use" for about three minutes.

With that order put right, a phone on nothing but its mobile network got through (once, 720p at about
30 fps). If both routers use a new port
for everybody they talk to, this way shouldn't work.

The steps in detail are in the [design notes](../01-from-anywhere.md) (in Japanese).

## What we measured

🔬 **The console sends each picture at a steady rate**, set by the bit rate you ask for. This is how long
first pictures of about the same size took to arrive (a still scene, once each):

| Bit rate asked for | Time to arrive |
|---|---|
| 5 Mbps | 63 ms |
| 8 Mbps | 40 ms |
| 15 Mbps | 21 ms |
| 30 Mbps | 14 ms |

So a higher bit rate doesn't only look better, it also responds sooner.

🔬 **The Fire TV Stick's decoder waits about half a second for a picture that never comes.** Each HEVC
picture lists older ones that may still be needed. If a lost one is on the list the decoder waits for it,
even when it isn't used, and everything behind it piled up until we saw 10 fps. Taking lost pictures off
the list before decoding kept it at 60 fps with one packet in twelve thrown away
([reference.cpp](../../core/src/reference.cpp)).

🔬 **The decoder takes about a quarter of a second to start.** Starting it before connecting saves the
first pictures.

🔬 **On a narrow line, honest reports make things worse.** Five times a second the app tells the console how many
packets got lost. The console then makes the pictures smaller, but adds spare data to make up for losses.
That helps against radio noise and floods a line that's already full: on one of 2 Mbps, what came grew from
about 2 to 13.5 Mbps, and the picture stopped.

| Share reported as lost | What the console allows itself |
|---|---|
| up to about 3% | much the same |
| more | about a fifth less every second |

So we watch for answers that take longer, the first sign of packets queueing up, and report a tenth as lost
before any are. The console only lowers the quality, and the same line kept about 60 fps
([line_watch.cpp](../../core/src/line_watch.cpp); measured in a calm scene).

🔬 **Below about 2 Mbps the console leaves out whole pictures**, at lower resolutions too. What saved the most
data was asking for half as many pictures.

🔬 **Smaller packets take less data.** At 720p and 30 fps with a limit of 2 Mbps, the pictures themselves were
only 55% of what came. The console adds at least one spare packet to every picture, as large as the others, so
smaller packets make for smaller spare ones. The limit seems to include those, so it could go down as well.

| Packet size, limit | Pictures | Spare | Sound | Headers | Pictures a second |
|---|---|---|---|---|---|
| 1280 bytes, 2 Mbps | 596 | 241 | 167 | 80 | 30 |
| 1280 bytes, 1.5 Mbps | 424 | 184 | 170 | 71 | about 20 |
| **400 bytes, 1.7 Mbps** | 607 | 77 | 183 | 150 | **30** |
| 400 bytes, 1.3 Mbps | 401 | – | 170 | – | 2 |

(In kbit/s, in a calm scene, over 8 to 24 seconds; the shorter ones read a little low, for the silence at the
start.) The console refused packets of 300 bytes. Asking for other sound changed nothing. 

🔬 **With a low limit, 60 fps was smoother than 30 for about the same data.** Short of room, the console leaves out
three pictures in a row, which at 60 fps is half as long. Compared on the same scene of a video (720p, packets of
400 bytes, a limit of 1.7 Mbps, 12 seconds each):

| Asked for | Total | Pictures a second | Left out |
|---|---|---|---|
| 720p, 30 fps (three times) | 1,053–1,114 | about 28 | about 5% |
| **720p, 60 fps (twice)** | 1,061–1,128 | **about 57** | **about 2–4%** |
| 540p, 30 fps | 1,073 | about 21 | about 20% |
| 360p, 30 fps | 1,079 | about 22 | about 20% |
| 1080p, 60 fps | 1,023 | about 47 | about 14% |

1.7 Mbps is only
enough for a calm scene: in actual play it fell to 21–27 fps and stood still for 0.2 to 0.4 seconds now and then,
so the apps use 2 Mbps.

## Further reading

- All of the above, as code: [core/](../../core)
- The originals: [Chiaki](https://git.sr.ht/~thestr4ng3r/chiaki) and
  [chiaki-ng](https://github.com/streetpea/chiaki-ng)
