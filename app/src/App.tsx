import React, {useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {Animated, AppState, BackHandler, Dimensions, Image, StyleSheet, Text, TouchableOpacity, View} from 'react-native';
import {type GamepadEvent, useGamepadEventHandler} from '@amazon-devices/react-native-kepler';
import {KeplerVideoSurfaceView} from '@amazon-devices/react-native-w3cmedia';
import native, {type FoundConsole, type Saved} from 'remoteplay-native';

import {language, words} from './words';
import {applyEvent, Button, type Pad, restingPad, wantsMenu, wantsToLeave} from './pad';

// The console sends each picture at the rate it's asked for, so a higher rate
// also brings pictures sooner.
const qualities = [
  {name: 'least', label: words.least, detail: words.leastDetail, hevc: true, height: 720, fps: 60, bitrateKbps: 2000},
  {name: 'light', label: words.light, detail: words.lightDetail, hevc: true, height: 1080, fps: 60, bitrateKbps: 8000},
  {name: 'normal', label: words.normal, detail: words.normalDetail, hevc: true, height: 1080, fps: 60, bitrateKbps: 15000},
  // As much as the line takes. The app finds out how much that is, see core/src/reach.h.
  {name: 'high', label: words.high, detail: words.highDetail, hevc: true, height: 1080, fps: 60, bitrateKbps: 240000},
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
  looking: {colour: '#969cb4', text: words.looking},
  on: {colour: '#5ee2a0', text: words.on},
  asleep: {colour: '#ffc45c', text: words.asleep},
  missing: {colour: '#969cb4', text: words.missing},
};

// Something is going on. The system's own mark for it can't be made to fit.
const Busy = () => {
  const light = useRef(new Animated.Value(0.25)).current;
  useEffect(() => {
    const to = (toValue: number) => Animated.timing(light, {toValue, duration: 600, useNativeDriver: true});
    const pulse = Animated.loop(Animated.sequence([to(1), to(0.25)]));
    pulse.start();
    return () => pulse.stop();
  }, [light]);
  return (
    <View style={[styles.mark, styles.ring, styles.now]}>
      <Animated.View style={[styles.pulse, {opacity: light}]} />
    </View>
  );
};

const Qualities = ({quality, onQuality}: {quality: Quality; onQuality: (quality: Quality) => void}) => (
  <>
    <Text style={styles.soft}>{words.quality}</Text>
    <View style={styles.track}>
      {qualities.map((q) => (
        <Choice key={q.name} kind="segment" chosen={q === quality} label={q.label} onPress={() => onQuality(q)} />
      ))}
    </View>
    <Text style={styles.detail}>{quality.detail}</Text>
  </>
);

const MeterChoice = ({meter, onMeter}: {meter: boolean; onMeter: () => void}) => (
  <Choice kind="quiet" label={`${words.meter}: ${meter ? words.yes : words.no}`} onPress={onMeter} />
);

const Home = ({saved, quality, meter, message, onPlay, onQuality, onMeter, onRegister}: {
  saved: Saved;
  quality: Quality;
  meter: boolean;
  message: string;
  onQuality: (quality: Quality) => void;
  onMeter: () => void;
  onPlay: () => void;
  onRegister: () => void;
}) => {
  const [power, setPower] = useState<Power>('looking');
  const [name, setName] = useState(saved.console);
  useEffect(() => {
    if (!saved.registered) return undefined;
    let here = true;
    let later: ReturnType<typeof setTimeout> | undefined;
    const look = () => {
      native.searchConsoles()
        .catch((): FoundConsole[] => [])
        .then((found) => {
          if (!here) return;
          const ours = found.find((c) => c.id === saved.id);
          if (ours) setName(ours.name);
          setPower(ours ? (ours.awake ? 'on' : 'asleep') : 'missing');
          // On its way into rest mode it doesn't answer for a while.
          if (!ours) later = setTimeout(look, 4000);
        });
    };
    look();
    return () => {
      here = false;
      if (later) clearTimeout(later);
    };
  }, [saved]);

  if (!saved.registered) {
    return (
      <Page>
        <View style={[styles.card, styles.narrow]}>
          <Text style={styles.title}>{words.welcome}</Text>
          <Text style={styles.soft}>{words.welcomeDetail}</Text>
          <View style={styles.gap} />
          <Choice first kind="primary" label={words.setUp} onPress={onRegister} />
        </View>
        <Text style={styles.message}>{message}</Text>
      </Page>
    );
  }
  return (
    <Page>
      <View style={[styles.card, styles.columns]}>
        <View style={styles.column}>
          <Text style={styles.title}>{name || 'PS5'}</Text>
          <View style={styles.power}>
            <View style={[styles.dot, {backgroundColor: powers[power].colour}]} />
            <Text style={styles.soft}>{powers[power].text}</Text>
          </View>
          <View style={styles.gap} />
          <Choice first kind="primary" label={words.play} onPress={onPlay} />
        </View>
        <View style={styles.between} />
        <View style={styles.column}>
          <Qualities quality={quality} onQuality={onQuality} />
          <MeterChoice meter={meter} onMeter={onMeter} />
          <Choice kind="quiet" label={words.setUpAgain} onPress={onRegister} />
        </View>
      </View>
      <Text style={styles.message}>{message}</Text>
      <Text style={styles.hint}>{words.howToEnd}</Text>
    </Page>
  );
};

// Says for a moment how the console is connected, and when the line gets
// narrow or recovers. A game needs its whole picture, so then it goes.
const LineBadge = ({narrow, text}: {narrow: boolean; text?: string}) => {
  const shown = useRef(new Animated.Value(0)).current;
  useEffect(() => {
    shown.setValue(1);
    const fade = Animated.timing(shown, {toValue: 0, delay: 3000, duration: 600, useNativeDriver: true});
    fade.start();
    return () => fade.stop();
  }, [narrow, shown, text]);
  const colour = narrow ? '#ffc85a' : '#fff';
  return (
    <Animated.View style={[styles.badge, {opacity: shown}]}>
      <View style={styles.house}>
        <View style={[styles.roof, {borderBottomColor: colour}]} />
        <View style={[styles.walls, {backgroundColor: colour}]} />
      </View>
      <Text style={styles.badgeText}>{text ?? (narrow ? words.busy : words.atHome)}</Text>
    </Animated.View>
  );
};

// What has to happen before there's a picture: what's done, what's going on,
// and what's still to come.
const Steps = ({names, now}: {names: string[]; now: number}) => (
  <View style={[styles.card, styles.steps]}>
    <Text style={styles.stepsTitle}>{words.connecting}</Text>
    {names.map((name, i) => (
      <View key={name} style={styles.step}>
        {i === now ? <Busy /> : (
          <View style={[styles.mark, styles.ring, i < now && styles.done]}>
            {i < now ? <View style={styles.tick} /> : null}
          </View>
        )}
        <Text style={[styles.stepText, i > now && styles.later]}>{name}</Text>
      </View>
    ))}
  </View>
);

// A number typed with the remote control.
const NumberPad = ({onDigit, onErase, onNext}: {
  onDigit: (digit: string) => void;
  onErase: () => void;
  onNext?: () => void;
}) => (
  <>
    {['123', '456', '789'].map((row, r) => (
      <View key={row} style={styles.line}>
        {row.split('').map((d) => (
          <Choice key={d} kind="digit" first={r === 0 && d === '1'} label={d} onPress={() => onDigit(d)} />
        ))}
      </View>
    ))}
    <View style={styles.line}>
      <Choice kind="digit" label={words.erase} onPress={onErase} />
      <Choice kind="digit" label="0" onPress={() => onDigit('0')} />
      {onNext ? <Choice kind="digit" label={words.next} onPress={onNext} /> : null}
    </View>
  </>
);

const Account = ({onDone}: {onDone: () => void}) => {
  const [number, setNumber] = useState('');
  const [wrong, setWrong] = useState(false);
  return (
    <Page>
      <Text style={styles.title}>{words.account}</Text>
      <Text style={[styles.message, styles.long]}>{wrong ? words.accountWrong : words.accountWhere}</Text>
      <Text style={styles.account}>{number || '–'}</Text>
      <NumberPad
        onDigit={(d) => {
          setWrong(false);
          setNumber((n) => (n.length < 20 ? n + d : n));
        }}
        onErase={() => setNumber((n) => n.slice(0, -1))}
        onNext={() => (native.saveAccount(number) ? onDone() : setWrong(true))}
      />
    </Page>
  );
};

const Register = ({onDone, onAccount}: {onDone: (message: string) => void; onAccount: () => void}) => {
  const [consoles, setConsoles] = useState<FoundConsole[] | null>(null);
  const [chosen, setChosen] = useState<FoundConsole | null>(null);
  const [pin, setPin] = useState('');
  const [message, setMessage] = useState('');

  const [search, setSearch] = useState(0);
  useEffect(() => {
    let here = true;
    setConsoles(null);
    setMessage('');
    native.searchConsoles()
      .then((found) => here && setConsoles(found))
      .catch((e: Error) => here && setMessage(e.message));
    return () => {
      here = false;
    };
  }, [search]);

  const type = (digit: string) => {
    if (!chosen || pin.length >= 8) return;
    const next = pin + digit;
    setPin(next);
    if (next.length < 8) return;
    setMessage(words.registering);
    native.registerConsole(chosen.address, next)
      .then(() => onDone(words.registered(chosen.name)))
      .catch((e: Error) => {
        setPin('');
        setMessage(e.message);
      });
  };

  if (!chosen) {
    return (
      <Page>
        <Text style={styles.title}>{words.choose}</Text>
        {consoles === null && !message ? <Busy /> : null}
        <Text style={styles.message}>
          {message || (consoles?.length === 0 ? words.noneFound : '')}
        </Text>
        {consoles?.map((c, i) => (
          <Choice key={c.address} first={i === 0} label={c.name} onPress={() => setChosen(c)} />
        ))}
        {consoles?.length || (consoles === null && !message) ? null : (
          <Choice first label={words.again} onPress={() => setSearch((n) => n + 1)} />
        )}
        <Choice kind="quiet" label={words.accountChange} onPress={onAccount} />
      </Page>
    );
  }
  return (
    <Page>
      <Text style={styles.title}>{words.pin}</Text>
      <Text style={styles.message}>
        {message || words.pinWhere}
      </Text>
      <Text style={styles.pin}>{pin.padEnd(8, '・')}</Text>
      <NumberPad onDigit={type} onErase={() => setPin((p) => p.slice(0, -1))} />
    </Page>
  );
};

const firstSteps = [words.find, words.connect, words.picture];

// Over the game. It goes on behind this.
const Menu = ({quality, meter, onQuality, onMeter, onKeep, onCreate, onStop, onRest}: {
  quality: Quality;
  meter: boolean;
  onQuality: (quality: Quality) => void;
  onMeter: () => void;
  onKeep: () => void;
  onCreate: () => void;
  onStop: () => void;
  onRest: () => void;
}) => (
  <View style={[StyleSheet.absoluteFill, styles.shade]}>
    <View style={styles.menu}>
      <Choice first label={words.keep} onPress={onKeep} />
      <View style={styles.settings}>
        <Qualities quality={quality} onQuality={onQuality} />
        <MeterChoice meter={meter} onMeter={onMeter} />
      </View>
      <Choice label={words.create} onPress={onCreate} />
      <Choice label={words.stop} onPress={onStop} />
      <Choice label={words.rest} onPress={onRest} />
      <Text style={[styles.hint, styles.centred]}>{words.touchpad}</Text>
    </View>
  </View>
);

const Game = ({quality, meter, menu, onQuality, onMeter, onMenu, onLeave, lastCircle}: {
  quality: Quality;
  meter: boolean;
  menu: boolean;
  onQuality: (quality: Quality) => void;
  onMeter: () => void;
  onMenu: (shown: boolean) => void;
  onLeave: (message: string) => void;
  lastCircle: React.MutableRefObject<number>;
}) => {
  const [names, setNames] = useState(firstSteps);
  const [now, setNow] = useState(0);
  const [playing, setPlaying] = useState(false);
  const [narrow, setNarrow] = useState(false);
  const [adjusting, setAdjusting] = useState(false);
  const [use, setUse] = useState('');
  const data = useRef({earlier: 0, latest: 0, renewed: 0});
  const surface = useRef('');
  const retries = useRef(0);
  const left = useRef(false);
  const away = useRef(false);
  const started = useRef(false);
  const menuShown = useRef(menu);
  menuShown.current = menu;

  const leave = useCallback((message: string) => {
    if (left.current) return;
    left.current = true;
    native.stop().finally(() => onLeave(message));
  }, [onLeave]);

  // Not a dependency of anything below: a new one mustn't make a new surface.
  const wanted = useRef(quality);
  const play = useCallback(() => {
    const q = wanted.current;
    if (surface.current && !left.current) native.play(surface.current, q.hevc, q.height, q.fps, q.bitrateKbps);
  }, []);

  // Connects anew. The last picture stays meanwhile.
  const renew = useCallback(() => {
    data.current.renewed = Date.now();
    setAdjusting(true);
    native.stop().then(play);
  }, [play]);

  useEffect(() => {
    if (wanted.current === quality) return;
    wanted.current = quality;
    renew();
  }, [quality, renew]);

  useEffect(() => {
    native.setListener((type, text, values) => {
      if (type === 'stage') {
        if (text === 'wake') setNames([words.wake, ...firstSteps.slice(1)]);
        setNow(text === 'picture' ? 2 : text === 'connect' ? 1 : 0);
      }
      if (type === 'playing') {
        setPlaying(true);
        started.current = true;
        setNarrow(false);
        setAdjusting(false);
        retries.current = 0;
      }
      if (type === 'times') {
        const d = data.current;
        // Counted on from one connection to the next, until the game is left.
        if (values.kilobytes < d.latest) {
          d.earlier += d.latest;
          d.latest = 0;
        }
        const total = (d.earlier + values.kilobytes) / 1000;
        d.latest = values.kilobytes;
        setUse(`${values.mbps.toFixed(1)} Mbps ・ ${total < 1000 ? `${Math.floor(total)} MB` : `${(total / 1000).toFixed(2)} GB`}`);
        // The least goes its own way. The others: down to less than half of what was allowed,
        // or of what already makes a good picture.
        const q = wanted.current;
        if (values.target > 0) setNarrow(q.name !== 'least' && values.target < Math.min(q.bitrateKbps, 30000) / 2);
        // Now and then a scene wants more than the console gives by itself.
        if (values.stuck && Date.now() - d.renewed > 120000) renew();
      }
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
      if (Date.now() - lastCircle.current <= 300) return true;
      if (started.current) onMenu(!menuShown.current);
      else leave('');  // there's nothing yet to go back to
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
  }, [lastCircle, leave, onMenu, play, renew]);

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
      {playing && meter ? <Text style={styles.meter}>{use}</Text> : null}
      {playing ? <LineBadge narrow={narrow} text={adjusting ? words.adjusting : undefined} /> : (
        <View style={[StyleSheet.absoluteFill, styles.waiting]}>
          <Image source={night} style={StyleSheet.absoluteFill} resizeMode="stretch" />
          <Steps names={names} now={now} />
        </View>
      )}
      {menu ? (
        <Menu
          quality={quality}
          meter={meter}
          onQuality={(next) => {
            onMenu(false);
            onQuality(next);
          }}
          onMeter={onMeter}
          onKeep={() => onMenu(false)}
          onCreate={() => {
            onMenu(false);
            // Once the controller is the game's again.
            setTimeout(() => native.setPad(Button.create, 0, 0, 0, 0, 0, 0), 300);
            setTimeout(() => native.setPad(0, 0, 0, 0, 0, 0, 0), 450);
          }}
          onStop={() => leave('')}
          onRest={() => {
            native.restAtTheEnd();
            leave('');
          }}
        />
      ) : null}
    </View>
  );
};

export const App = () => {
  const [saved, setSaved] = useState<Saved>(() => {
    native.setLanguage(language);
    native.note(`language ${language}, screen ${Dimensions.get('window').width}x${Dimensions.get('window').height}`);
    return native.load();
  });
  const [page, setPage] = useState<'home' | 'account' | 'register' | 'game'>(
    () => (saved.registered && saved.autoplay ? 'game' : 'home'),
  );
  const [message, setMessage] = useState('');
  const [quality, setQuality] = useState(() => qualityNamed(saved.quality));

  const [meter, setMeter] = useState(saved.meter);
  const chooseQuality = (next: Quality) => {
    setQuality(next);
    native.saveQuality(next.name);
  };
  const switchMeter = () => {
    setMeter(!meter);
    native.saveMeter(!meter);
  };

  const goHome = useCallback((text: string) => {
    setSaved(native.load());
    setMessage(text);
    setMenu(false);
    setHeld(false);
    holding.current = false;
    setPage('home');
  }, []);

  // The one listener for the controller. While it's on, the controller no
  // longer moves around the screen, so it's on only during a game.
  const pad = useRef(restingPad);
  const lastCircle = useRef(0);
  const seen = useRef(new Set<string>());
  const [menu, setMenu] = useState(false);
  // The buttons that opened the menu are still down. Let through, their release would press what's in it.
  const [held, setHeld] = useState(false);
  const holding = useRef(false);
  const inGame = page === 'game' && (!menu || held);  // the menu is for the controller to move around in
  const leaveGame = useRef(goHome);
  leaveGame.current = goHome;
  const take = useCallback((next: Pad, names: string[]) => {
    // Says once for each what the controller sends, used or not: the names
    // differ from one controller to the next.
    for (const name of names) {
      if (seen.current.has(name)) continue;
      seen.current.add(name);
      native.note(`controller event ${name}${next === pad.current ? ' (no change)' : ''}`);
    }
    if (next === pad.current) return;
    // eslint-disable-next-line no-bitwise
    if (next.buttons & Button.circle) lastCircle.current = Date.now();
    pad.current = next;
    if (holding.current) {
      lastCircle.current = Date.now();  // Vega may take one of them for the back button
      if (next.buttons !== 0) return;
      holding.current = false;
      setTimeout(() => setHeld(false), 200);
      return;
    }
    if (wantsMenu(next)) {
      holding.current = true;
      setHeld(true);
      setMenu(true);
      return;
    }
    native.setPad(next.buttons, next.l2, next.r2, next.leftX, next.leftY, next.rightX, next.rightY);
    if (wantsToLeave(next)) native.stop().finally(() => leaveGame.current(''));
  }, []);
  const {setEnabled} = useGamepadEventHandler(useCallback((event: GamepadEvent) => {
    const names = event.eventType === 'axis' ? Object.keys(event.axis ?? {}) : [event.eventType];
    take(applyEvent(pad.current, event), names);
  }, [take]));
  useEffect(() => {
    if (!holding.current) pad.current = restingPad;
    if (menu) native.setPad(0, 0, 0, 0, 0, 0, 0);  // nothing stays held down in the game
    setEnabled(inGame);
  }, [inGame, menu, setEnabled]);

  useEffect(() => {
    if (page !== 'register' && page !== 'account') return undefined;
    const back = BackHandler.addEventListener('hardwareBackPress', () => {
      goHome('');
      return true;
    });
    return () => back.remove();
  }, [goHome, page]);

  if (page === 'game') {
    return (
      <Game
        quality={quality}
        meter={meter}
        menu={menu}
        onQuality={chooseQuality}
        onMeter={switchMeter}
        onMenu={setMenu}
        onLeave={goHome}
        lastCircle={lastCircle}
      />
    );
  }
  if (page === 'account') {
    return (
      <Account
        onDone={() => {
          setSaved(native.load());
          setPage('register');
        }}
      />
    );
  }
  if (page === 'register') return <Register onDone={goHome} onAccount={() => setPage('account')} />;
  return (
    <Home
      saved={saved}
      quality={quality}
      meter={meter}
      message={message}
      onPlay={() => setPage('game')}
      onQuality={chooseQuality}
      onMeter={switchMeter}
      onRegister={() => setPage(saved.account ? 'register' : 'account')}
    />
  );
};

// All sizes below are for a screen 1920 wide. The system counts its own way: on a stick it's 960.
const unit = (Dimensions.get('window').width || 960) / 1920;
const notSizes = new Set(['flex', 'opacity', 'fontWeight']);
const sized = <T extends Record<string, object>>(all: T): T =>
  Object.fromEntries(Object.entries(all).map(([name, style]) => [
    name,
    Object.fromEntries(Object.entries(style).map(([key, value]) => [
      key,
      typeof value === 'number' && !notSizes.has(key) ? value * unit : value,
    ])),
  ])) as T;

const styles = StyleSheet.create(sized({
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
  now: {borderColor: '#7a96ff'},
  pulse: {width: 20, height: 20, borderRadius: 10, backgroundColor: '#7a96ff'},
  done: {backgroundColor: '#5ee2a0', borderColor: '#5ee2a0'},
  tick: {
    width: 11, height: 20, marginTop: -5, borderRightWidth: 4, borderBottomWidth: 4, borderColor: '#0c1022',
    transform: [{rotate: '45deg'}],
  },
  shade: {backgroundColor: 'rgba(5,8,20,0.6)', alignItems: 'center', justifyContent: 'center'},
  menu: {backgroundColor: 'rgba(20,26,54,0.96)', borderRadius: 44, padding: 36, width: 900},
  centred: {textAlign: 'center', marginTop: 16},
  settings: {marginHorizontal: 10, marginVertical: 18},
  meter: {position: 'absolute', left: 24, top: 14, color: 'rgba(255,255,255,0.85)', fontSize: 22},
  long: {width: 1200, lineHeight: 42},
  account: {color: '#fff', fontSize: 52, letterSpacing: 4, marginVertical: 12},
  house: {alignItems: 'center'},
  roof: {
    width: 0, height: 0, borderLeftWidth: 14, borderRightWidth: 14, borderBottomWidth: 12,
    borderLeftColor: 'transparent', borderRightColor: 'transparent',
  },
  walls: {width: 18, height: 11},
}));
