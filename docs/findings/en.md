# What measuring PS5 remote play taught us

[日本語](ja.md)

What we measured against a real PS5 while writing a remote play client from
scratch. How the protocol works is [explained elsewhere](../protocol/en.md). This
is about **what we wanted to know, how we measured it, what came out, and where
we went wrong**.

> **First of all.** One home, one PS5 (system 14.42), on December 30 and 31, 2026.
> There are few repetitions, and another home or system may differ. Where it says
> "probably", it's a guess we haven't checked.

## At a glance

| Question | Answer |
|---|---|
| How high can the limit go? | 250 Mbps still gives a picture. **Told of 300 Mbps or more, it sends only sound** |
| What does more bring? | Better pictures in sudden movement, and each one complete sooner |
| How little will do? | At 60 fps, **about 1.1 Mbps (0.5 GB an hour)** |
| To save data, fewer pixels or fewer pictures? | **Neither.** Smaller packets |
| On a narrow line, report losses honestly? | It makes things worse. Report more than there are, **before** there are any |
| Can the quality go up while playing? | Down takes seconds. Up takes a new connection |

## 1. What a higher limit changes

When connecting, the app tells the PS5 how many Mbps the line has. We had always
said 30, for no particular reason. Only when asked "why limit the best quality at
all?" did we measure it.

**Wired, the same scene (a game's menu with a moving background), values there and back, 12 to 20 seconds each:**

| Limit | Until a picture is complete, on average | Used | Lost |
|---|---|---|---|
| 30 Mbps | 5.1 ms | 9.4 Mbps | 0 |
| 50 Mbps | 3.2 ms | 9.6 Mbps | 0 |
| 100 Mbps | 1.8 ms | 9.9 Mbps | 0 |
| 200 Mbps | 1.0 ms | 9.4 Mbps | 0 |
| 250 Mbps | gives a picture (seen in a calm scene) | | 0 |
| 300, 400, 500, 1000 Mbps | **no picture at all, only sound** | | |

The PS5 sends out each picture at the speed it was told. So the higher that is, the
sooner it's complete, even in a calm scene. The edge is somewhere between 250 and 300,
probably near 2²⁸ (268 Mbps), which we haven't checked.

**In real play it used more, too** (5 GHz Wi-Fi, the same game but not the same scenes):

| | Limit 30 | Limit 100 |
|---|---|---|
| Measured for | 53 min | 6 min |
| Average | 9.7 Mbps | 22.6 Mbps |
| Highest average over 5 s | 25 Mbps | 51 Mbps |
| Largest picture in each 5 s, median | 54 KB | 111 KB |
| Pictures lost | about 1 a minute | about 3 a minute |

At the moments when most of the picture has to be drawn again, there's twice the data
for it. The player's words were that "sudden movements look cleaner". The price is
that more arrives in bursts, and Wi-Fi loses more of them.

**So there's no fixed number any more.** *High* first says 240 Mbps. When something gets
lost the PS5 comes down by itself; the app remembers where it settled and begins the next
time at one and a half times that. The first game went from 240 to about 93 Mbps. It lost 31
pictures in its first 30 seconds, so the beginning can still be better ([reach.h](../../core/src/reach.h)).

## 2. Quickly down, slowly up

Every second the PS5 says what it allows itself.

- Told of more than about 3 % lost, it goes down by about a fifth every second.
- Up again is very slow: 0.05 Mbps in 5 seconds in one recording.
- It never goes above what it was told at the start.

Once down, it practically stays there. For more, one has to connect again.

## 3. On a narrow line

Told honestly of losses, the PS5 makes the picture smaller but also adds spare data to
make up for them. On a 2 Mbps line that grew to 13.5 Mbps, and the picture stopped.

What helped was to **notice before anything is lost**. When answers begin to take longer,
data is piling up on the way. Told then that "a tenth got lost", the PS5 lowers only the
quality, and kept about 60 fps on the same line (measured in a calm scene).

## 4. How little will do

What helped most was neither resolution nor frame rate but **packets of 400 bytes instead
of 1280**. The PS5 adds at least one spare packet to each picture, as large as the others.
Smaller packets make for smaller spare ones.

A lower resolution made it worse. From 720p to 540p or 360p the data stayed the same, and
the pictures left out went from about 5 % to about 20 %. Going from 30 to 60 fps took no more
data and was twice as smooth. [The full tables](../protocol/en.md#what-we-measured)

But how much is needed depends on the scene. Numbers found in calm scenes broke as soon as
somebody played. Now the app feels its way down during play and remembers where pictures
began to go missing. Over four minutes of play that came to 1.07 Mbps on average. About 10 % of
the pictures were missing then, and it has been made stricter since ([thrift.h](../../core/src/thrift.h)).

## 5. Wi-Fi

In the same room with the same phone, going from 2.4 to 5 GHz took lost data from about 2 % to
none, and the time for a picture from 9–44 ms to 6 ms on average and 20 at most. Try
this before any setting.

## 6. Where we went wrong

So that nobody has to fall into the same holes.

- **Deciding on calm scenes.** Splendid numbers, until somebody played. Compare the same scene, and look at the picture.
- **Taking a black screen for a triumph.** Hardly any data and nothing lost: because there was nothing to see.
- **Looking only at speed.** 200 Mbps was the fastest, and the picture was a broken grey. Our own code silently threw
  away the first picture for being too large. The numbers said "0 lost".
- **Measuring too much.** After many connections in a short time the PS5 stopped accepting any until it was restarted.
- **Forgetting why a number was chosen.** Nobody doubted the 30 Mbps until somebody asked.

## To measure it yourself

    connect with tools/register.py and tools/capture.py (see docs/building.md to get ready)
    KBPS=100000 EACH_SECOND=1 tools/capture.py 15 out.h265 hevc 1080 60
    ffmpeg -v warning -i out.h265 -f null -      # no warnings: the picture isn't broken

[tools/narrow_line.py](../../tools/narrow_line.py) imitates a narrow line. Leave 15 seconds or more between two
connections. If you see something else, [tell us](https://github.com/monyuonyu/open-remoteplay/issues).
