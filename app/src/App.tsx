import React, {useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {ActivityIndicator, Animated, AppState, BackHandler, Image, StyleSheet, Text, TouchableOpacity, View} from 'react-native';
import {type GamepadEvent, useGamepadEventHandler} from '@amazon-devices/react-native-kepler';
import {KeplerVideoSurfaceView} from '@amazon-devices/react-native-w3cmedia';
import native, {type FoundConsole, type Saved} from 'remoteplay-native';

import {applyEvent, Button, restingPad, wantsToLeave} from './pad';

// The console sends each picture at the rate it's asked for, so a higher rate
// also brings pictures sooner.
const qualities = [
  {name: 'least', label: '最小', detail: '2 Mbps まで・30コマ。通信量を気にするとき', hevc: true, height: 720, fps: 30, bitrateKbps: 2000},
  {name: 'light', label: '節約', detail: '8 Mbps まで・60コマ', hevc: true, height: 1080, fps: 60, bitrateKbps: 8000},
  {name: 'normal', label: '標準', detail: '15 Mbps まで・60コマ', hevc: true, height: 1080, fps: 60, bitrateKbps: 15000},
  {name: 'high', label: '高画質', detail: '30 Mbps まで・60コマ', hevc: true, height: 1080, fps: 60, bitrateKbps: 30000},
];
type Quality = (typeof qualities)[number];
const qualityNamed = (name: string): Quality => qualities.find((q) => q.name === name) ?? qualities[2];

// The console holds on to a connection that broke off for up to half a minute.
const maxRetries = 12;

const night = require('../assets/image/night.png');
const primary = require('../assets/image/primary.png');

// Night blue with two faint lights in it, behind everything but a game.
const Page = ({children}: {children: React.ReactNode}) => (
  <View style={styles.page}>
    <Image source={night} style={StyleSheet.absoluteFill} resizeMode="stretch" />
    {children}
  </View>
);

interface ButtonProps {
  label: string;
  onPress: () => void;
  first?: boolean;
  kind?: 'primary' | 'segment' | 'quiet' | 'digit' | 'row';
  chosen?: boolean;
}

// What the remote control is on has a clear ring around it and grows a little.
const Choice = ({label, onPress, first, kind = 'row', chosen}: ButtonProps) => {
  const [focused, setFocused] = useState(false);
  return (
    <TouchableOpacity
      activeOpacity={0.8}
      hasTVPreferredFocus={first}
      onFocus={() => setFocused(true)}
      onBlur={() => setFocused(false)}
      onPress={onPress}
      style={[styles.choice, styles[kind], chosen && styles.chosen, focused && styles.focused]}>
      {kind === 'primary' ? <Image source={primary} style={styles.fill} resizeMode="stretch" /> : null}
      <Text style={[styles.choiceText, styles[`${kind}Text` as const], chosen && styles.chosenText]}>{label}</Text>
    </TouchableOpacity>
  );
};

type Power = 'looking' | 'on' | 'asleep' | 'missing';
const powers: Record<Power, {colour: string; text: string}> = {
  looking: {colour: '#969cb4', text: '確かめています…'},
  on: {colour: '#5ee2a0', text: '起動中'},
  asleep: {colour: '#ffc45c', text: 'スタンバイ・遊ぶと起こします'},
  missing: {colour: '#969cb4', text: '家の中に見つかりません'},
};

const Home = ({saved, quality, message, onPlay, onQuality, onRegister}: {
  saved: Saved;
  quality: Quality;
  message: string;
  onQuality: (quality: Quality) => void;
  onPlay: () => void;
  onRegister: () => void;
}) => {
  const [power, setPower] = useState<Power>('looking');
  useEffect(() => {
    if (!saved.registered) return undefined;
    let here = true;
    native.searchConsoles()
      .then((found) => {
        const ours = found.find((c) => c.name === saved.console);
        if (here) setPower(ours ? (ours.awake ? 'on' : 'asleep') : 'missing');
      })
      .catch(() => here && setPower('missing'));
    return () => {
      here = false;
    };
  }, [saved]);

  if (!saved.registered) {
    return (
      <Page>
        <View style={[styles.card, styles.narrow]}>
          <Text style={styles.title}>PS5 を、この画面で。</Text>
          <Text style={styles.soft}>
            はじめに、家の PS5 を登録します。PS5 の電源を入れて、同じ Wi-Fi につないでください。
          </Text>
          <View style={styles.gap} />
          <Choice first kind="primary" label="PS5 を登録する" onPress={onRegister} />
        </View>
        <Text style={styles.message}>{message}</Text>
      </Page>
    );
  }
  return (
    <Page>
      <View style={[styles.card, styles.columns]}>
        <View style={styles.column}>
          <Text style={styles.title}>{saved.console || 'PS5'}</Text>
          <View style={styles.power}>
            <View style={[styles.dot, {backgroundColor: powers[power].colour}]} />
            <Text style={styles.soft}>{powers[power].text}</Text>
          </View>
          <View style={styles.gap} />
          <Choice first kind="primary" label="遊ぶ" onPress={onPlay} />
        </View>
        <View style={styles.between} />
        <View style={styles.column}>
          <Text style={styles.soft}>画質</Text>
          <View style={styles.track}>
            {qualities.map((q) => (
              <Choice key={q.name} kind="segment" chosen={q === quality} label={q.label} onPress={() => onQuality(q)} />
            ))}
          </View>
          <Text style={styles.detail}>{quality.detail}</Text>
          <Choice kind="quiet" label="PS5 を登録し直す" onPress={onRegister} />
        </View>
      </View>
      <Text style={styles.message}>{message}</Text>
      <Text style={styles.hint}>終わるときは、リモコンの「戻る」か、コントローラーの L1 + R1 + OPTIONS</Text>
    </Page>
  );
};

// Says for a moment how the console is connected, and when the line gets
// narrow or recovers. A game needs its whole picture, so then it goes.
const LineBadge = ({narrow}: {narrow: boolean}) => {
  const shown = useRef(new Animated.Value(0)).current;
  useEffect(() => {
    shown.setValue(1);
    const fade = Animated.timing(shown, {toValue: 0, delay: 3000, duration: 600, useNativeDriver: true});
    fade.start();
    return () => fade.stop();
  }, [narrow, shown]);
  const colour = narrow ? '#ffc85a' : '#fff';
  return (
    <Animated.View style={[styles.badge, {opacity: shown}]}>
      <View style={styles.house}>
        <View style={[styles.roof, {borderBottomColor: colour}]} />
        <View style={[styles.walls, {backgroundColor: colour}]} />
      </View>
      <Text style={styles.badgeText}>{narrow ? '家の中・回線が混んでいるので画質を下げています' : '家の中'}</Text>
    </Animated.View>
  );
};

// What has to happen before there's a picture: what's done, what's going on,
// and what's still to come.
const Steps = ({names, now}: {names: string[]; now: number}) => (
  <View style={[styles.card, styles.steps]}>
    <Text style={styles.stepsTitle}>PS5 につないでいます</Text>
    {names.map((name, i) => (
      <View key={name} style={styles.step}>
        {i === now ? <ActivityIndicator size="small" color="#7a96ff" style={styles.mark} /> : (
          <View style={[styles.mark, styles.ring, i < now && styles.done]}>
            {i < now ? <View style={styles.tick} /> : null}
          </View>
        )}
        <Text style={[styles.stepText, i > now && styles.later]}>{name}</Text>
      </View>
    ))}
  </View>
);

const Register = ({onDone}: {onDone: (message: string) => void}) => {
  const [consoles, setConsoles] = useState<FoundConsole[] | null>(null);
  const [chosen, setChosen] = useState<FoundConsole | null>(null);
  const [pin, setPin] = useState('');
  const [message, setMessage] = useState('');

  useEffect(() => {
    let here = true;
    native.searchConsoles()
      .then((found) => here && setConsoles(found))
      .catch((e: Error) => here && setMessage(e.message));
    return () => {
      here = false;
    };
  }, []);

  const type = (digit: string) => {
    if (!chosen || pin.length >= 8) return;
    const next = pin + digit;
    setPin(next);
    if (next.length < 8) return;
    setMessage('登録しています…');
    native.registerConsole(chosen.address, next)
      .then(() => onDone(`${chosen.name} を登録しました`))
      .catch((e: Error) => {
        setPin('');
        setMessage(e.message);
      });
  };

  if (!chosen) {
    return (
      <Page>
        <Text style={styles.title}>登録する PS5 を選んでください</Text>
        {consoles === null && !message ? <ActivityIndicator size="large" color="#fff" /> : null}
        <Text style={styles.message}>
          {message || (consoles?.length === 0 ? 'PS5 が見つかりません。電源を入れてください' : '')}
        </Text>
        {consoles?.map((c, i) => (
          <Choice key={c.address} first={i === 0} label={c.name} onPress={() => setChosen(c)} />
        ))}
      </Page>
    );
  }
  return (
    <Page>
      <Text style={styles.title}>PS5 に出ている8桁の番号</Text>
      <Text style={styles.message}>
        {message || 'PS5 の 設定 → システム → リモートプレイ → 機器をペアリング'}
      </Text>
      <Text style={styles.pin}>{pin.padEnd(8, '・')}</Text>
      {['123', '456', '789'].map((row, r) => (
        <View key={row} style={styles.line}>
          {row.split('').map((d) => (
            <Choice key={d} kind="digit" first={r === 0 && d === '1'} label={d} onPress={() => type(d)} />
          ))}
        </View>
      ))}
      <View style={styles.line}>
        <Choice kind="digit" label="0" onPress={() => type('0')} />
        <Choice kind="digit" label="消す" onPress={() => setPin((p) => p.slice(0, -1))} />
      </View>
    </Page>
  );
};

const firstSteps = ['PS5 を探す', '接続する', '映像を受け取る'];

const Game = ({quality, onLeave, lastCircle}: {
  quality: Quality;
  onLeave: (message: string) => void;
  lastCircle: React.MutableRefObject<number>;
}) => {
  const [names, setNames] = useState(firstSteps);
  const [now, setNow] = useState(0);
  const [playing, setPlaying] = useState(false);
  const [narrow, setNarrow] = useState(false);
  const surface = useRef('');
  const retries = useRef(0);
  const left = useRef(false);
  const away = useRef(false);

  const leave = useCallback((message: string) => {
    if (left.current) return;
    left.current = true;
    native.stop().finally(() => onLeave(message));
  }, [onLeave]);

  const play = useCallback(() => {
    if (surface.current && !left.current)
      native.play(surface.current, quality.hevc, quality.height, quality.fps, quality.bitrateKbps);
  }, [quality]);

  useEffect(() => {
    native.setListener((type, text, values) => {
      if (type === 'stage') {
        if (text.includes('起こして')) setNames(['PS5 を起こす', ...firstSteps.slice(1)]);
        setNow(text.includes('映像') ? 2 : text.includes('接続') ? 1 : 0);
      }
      if (type === 'playing') {
        setPlaying(true);
        setNarrow(false);
        retries.current = 0;
      }
      // The console has come down to less than half of what it was allowed.
      if (type === 'times' && values.target > 0) setNarrow(values.target < quality.bitrateKbps / 2);
      if (type !== 'ended') return;
      if (values.retry && retries.current < maxRetries) {
        retries.current += 1;
        setPlaying(false);
        setNow(0);
        // The console takes a moment to let go of the last connection.
        native.stop().then(() => setTimeout(play, 2500));
      } else {
        leave(text);
      }
    });
    const back = BackHandler.addEventListener('hardwareBackPress', () => {
      // Vega also takes the controller's circle for the back button.
      if (Date.now() - lastCircle.current > 300) leave('');
      return true;
    });
    // Out of sight, let go of the console: left hanging, it would turn away
    // the next connection for a while.
    const state = AppState.addEventListener('change', (now) => {
      native.note(`app state ${now}`);
      if (now === 'background') native.stop();
      if (now === 'active' && away.current) {
        setPlaying(false);
        setNow(0);
        play();
      }
      if (now !== 'inactive') away.current = now === 'background';
    });
    return () => {
      native.setListener(() => {});
      back.remove();
      state.remove();
    };
  }, [lastCircle, leave, play, quality]);

  // Made once: it must not be touched while the picture is on it.
  const picture = useMemo(() => (
    <KeplerVideoSurfaceView
      style={StyleSheet.absoluteFill}
      onSurfaceViewCreated={(handle: string) => {
        // Vega can say so twice for one surface.
        if (surface.current === handle) return;
        surface.current = handle;
        play();
      }}
      onSurfaceViewDestroyed={() => {
        surface.current = '';
      }}
    />
  ), [play]);

  return (
    <View style={styles.game}>
      {picture}
      {playing ? <LineBadge narrow={narrow} /> : (
        <View style={[StyleSheet.absoluteFill, styles.waiting]}>
          <Image source={night} style={StyleSheet.absoluteFill} resizeMode="stretch" />
          <Steps names={names} now={now} />
        </View>
      )}
    </View>
  );
};

export const App = () => {
  const [saved, setSaved] = useState<Saved>(() => native.load());
  const [page, setPage] = useState<'home' | 'register' | 'game'>(
    () => (saved.registered && saved.autoplay ? 'game' : 'home'),
  );
  const [message, setMessage] = useState('');
  const [quality, setQuality] = useState(() => qualityNamed(saved.quality));

  const goHome = useCallback((text: string) => {
    setSaved(native.load());
    setMessage(text);
    setPage('home');
  }, []);

  // The one listener for the controller. While it's on, the controller no
  // longer moves around the screen, so it's on only during a game.
  const pad = useRef(restingPad);
  const lastCircle = useRef(0);
  const seen = useRef(new Set<string>());
  const inGame = page === 'game';
  const leaveGame = useRef(goHome);
  leaveGame.current = goHome;
  const {setEnabled} = useGamepadEventHandler(useCallback((event: GamepadEvent) => {
    const next = applyEvent(pad.current, event);
    // Says once for each what the controller sends, used or not: the names
    // differ from one controller to the next.
    const names = event.eventType === 'axis' ? Object.keys(event.axis ?? {}) : [event.eventType];
    for (const name of names) {
      if (seen.current.has(name)) continue;
      seen.current.add(name);
      native.note(`controller event ${name}${next === pad.current ? ' (no change)' : ''}`);
    }
    if (next === pad.current) return;
    // eslint-disable-next-line no-bitwise
    if (next.buttons & Button.circle) lastCircle.current = Date.now();
    pad.current = next;
    native.setPad(next.buttons, next.l2, next.r2, next.leftX, next.leftY, next.rightX, next.rightY);
    if (wantsToLeave(next)) native.stop().finally(() => leaveGame.current(''));
  }, []));
  useEffect(() => {
    pad.current = restingPad;
    setEnabled(inGame);
  }, [inGame, setEnabled]);

  useEffect(() => {
    if (page !== 'register') return undefined;
    const back = BackHandler.addEventListener('hardwareBackPress', () => {
      goHome('');
      return true;
    });
    return () => back.remove();
  }, [goHome, page]);

  if (page === 'game') return <Game quality={quality} onLeave={goHome} lastCircle={lastCircle} />;
  if (page === 'register') return <Register onDone={goHome} />;
  return (
    <Home
      saved={saved}
      quality={quality}
      message={message}
      onPlay={() => setPage('game')}
      onQuality={(next) => {
        setQuality(next);
        native.saveQuality(next.name);
      }}
      onRegister={() => setPage('register')}
    />
  );
};

const styles = StyleSheet.create({
  game: {flex: 1, backgroundColor: '#000'},
  page: {flex: 1, backgroundColor: '#0b1020', alignItems: 'center', justifyContent: 'center'},
  waiting: {backgroundColor: '#0b1020', alignItems: 'center', justifyContent: 'center'},
  card: {
    borderRadius: 44, borderWidth: 2, borderColor: 'rgba(255,255,255,0.12)',
    backgroundColor: 'rgba(255,255,255,0.08)', padding: 56,
  },
  narrow: {width: 1000},
  columns: {width: 1500, flexDirection: 'row'},
  column: {flex: 1},
  between: {width: 64},
  gap: {height: 40},
  title: {color: '#f2f4ff', fontSize: 56, fontWeight: '600', marginBottom: 12},
  soft: {color: 'rgba(214,220,245,0.75)', fontSize: 28, lineHeight: 42},
  detail: {color: 'rgba(214,220,245,0.75)', fontSize: 24, marginTop: 18, marginBottom: 18},
  power: {flexDirection: 'row', alignItems: 'center'},
  dot: {width: 16, height: 16, borderRadius: 8, marginRight: 14},
  track: {flexDirection: 'row', marginTop: 16, padding: 6, borderRadius: 34, backgroundColor: 'rgba(0,0,0,0.3)'},
  message: {color: '#b8c2dd', fontSize: 28, marginTop: 28, minHeight: 40, textAlign: 'center'},
  hint: {color: '#7f8aa8', fontSize: 22, marginTop: 8},
  choice: {alignItems: 'center', justifyContent: 'center', borderWidth: 4, borderColor: 'transparent', overflow: 'hidden'},
  fill: {position: 'absolute', left: 0, top: 0, width: '100%', height: '100%'},
  primary: {height: 104, borderRadius: 52, backgroundColor: '#5b62ff'},
  segment: {flex: 1, height: 76, borderRadius: 30},
  quiet: {height: 72, borderRadius: 36},
  digit: {width: 150, height: 92, margin: 8, borderRadius: 28, backgroundColor: 'rgba(255,255,255,0.1)'},
  row: {minWidth: 620, height: 96, margin: 10, borderRadius: 32, backgroundColor: 'rgba(255,255,255,0.1)'},
  chosen: {backgroundColor: 'rgba(255,255,255,0.2)'},
  focused: {borderColor: '#fff', transform: [{scale: 1.03}]},
  choiceText: {color: '#f2f4ff', fontWeight: '600'},
  primaryText: {fontSize: 38},
  segmentText: {fontSize: 28, color: 'rgba(214,220,245,0.75)'},
  quietText: {fontSize: 26, color: 'rgba(214,220,245,0.75)'},
  digitText: {fontSize: 36},
  rowText: {fontSize: 32},
  chosenText: {color: '#f2f4ff'},
  line: {flexDirection: 'row'},
  pin: {color: '#fff', fontSize: 64, letterSpacing: 14, marginVertical: 16},
  badge: {
    position: 'absolute', top: 28, alignSelf: 'center', flexDirection: 'row', alignItems: 'center',
    height: 60, borderRadius: 30, paddingHorizontal: 26, backgroundColor: 'rgba(0,0,0,0.55)',
  },
  badgeText: {color: '#fff', fontSize: 26, marginLeft: 14},
  steps: {width: 760},
  stepsTitle: {color: '#f2f4ff', fontSize: 40, fontWeight: '600', marginBottom: 24},
  step: {flexDirection: 'row', alignItems: 'center', height: 68},
  stepText: {color: '#f2f4ff', fontSize: 30, marginLeft: 26},
  later: {color: 'rgba(214,220,245,0.55)'},
  mark: {width: 44, height: 44, alignItems: 'center', justifyContent: 'center'},
  ring: {borderRadius: 22, borderWidth: 4, borderColor: 'rgba(255,255,255,0.25)'},
  done: {backgroundColor: '#5ee2a0', borderColor: '#5ee2a0'},
  tick: {
    width: 11, height: 20, marginTop: -5, borderRightWidth: 4, borderBottomWidth: 4, borderColor: '#0c1022',
    transform: [{rotate: '45deg'}],
  },
  house: {alignItems: 'center'},
  roof: {
    width: 0, height: 0, borderLeftWidth: 14, borderRightWidth: 14, borderBottomWidth: 12,
    borderLeftColor: 'transparent', borderRightColor: 'transparent',
  },
  walls: {width: 18, height: 11},
});
