// What's on the screen, in the language of the TV. English and Japanese are here, the others come from translations/.
import {translations} from './translations';

const en = {
  play: 'Play',
  quality: 'Quality',
  least: 'Least',
  leastDetail: 'Keeps finding the least data that still plays',
  light: 'Saver',
  lightDetail: 'Up to 8 Mbps',
  normal: 'Standard',
  normalDetail: 'Up to 15 Mbps',
  high: 'High',
  highDetail: 'The best picture, the soonest. For playing at home',
  looking: 'Checking…',
  on: 'On',
  asleep: 'Resting · playing wakes it',
  missing: 'Not found at home',
  setUp: 'Set up a PS5',
  setUpAgain: 'Set up again',
  welcome: 'Your PS5, on this screen.',
  welcomeDetail: 'First, set up the PS5 in your home. Turn it on, on the same network as this TV.',
  howToEnd: 'While playing, Back on the remote or L1 + R1 + CREATE on the controller opens the menu. L1 + R1 + OPTIONS stops',
  choose: 'Which PS5?',
  noneFound: 'No PS5 found. Turn it on, and check the network',
  pin: 'The 8-digit number on your PS5',
  pinWhere: 'On the PS5: Settings → System → Remote Play → Link Device',
  registering: 'Setting up…',
  registered: (name: string) => `${name} is set up`,
  account: 'Your PSN account number',
  accountWhere:
    'A number of up to 20 digits, not your online ID. The Android app or tools/psn_account_id.py finds it: see the README. No password is needed here.',
  accountWrong: "That isn't an account number",
  accountChange: 'Change the account number',
  next: 'Next',
  erase: 'Erase',
  connecting: 'Connecting to the PS5',
  find: 'Find the PS5',
  wake: 'Wake the PS5',
  connect: 'Connect',
  picture: 'Receive the picture',
  atHome: 'At home',
  busy: 'At home · the connection is busy, so the quality is lower for now',
  adjusting: 'Adjusting the quality…',
  meter: 'Always show data use',
  yes: 'Yes',
  no: 'No',
  again: 'Search again',
  keep: 'Keep playing',
  stop: 'Stop playing',
  rest: 'Put the PS5 in rest mode and stop',
  create: 'Press CREATE (screenshots, video)',
  touchpad: 'CREATE stands in for the touchpad. Hold it and move the right stick to swipe',
};
export type Words = typeof en;

const ja: Words = {
  play: '遊ぶ',
  quality: '画質',
  least: '最小',
  leastDetail: '遊べるぎりぎりまで、自動で減らし続けます',
  light: '節約',
  lightDetail: '8 Mbps まで',
  normal: '標準',
  normalDetail: '15 Mbps まで',
  high: '高画質',
  highDetail: 'いちばんきれいで、いちばん速い。家の中向き',
  looking: '確かめています…',
  on: '起動中',
  asleep: 'スタンバイ・遊ぶと起こします',
  missing: '家の中に見つかりません',
  setUp: 'PS5 を登録する',
  setUpAgain: 'PS5 を登録し直す',
  welcome: 'PS5 を、この画面で。',
  welcomeDetail: 'はじめに、家の PS5 を登録します。PS5 の電源を入れて、このテレビと同じネットワークにつないでください。',
  howToEnd: '遊んでいる間は、リモコンの「戻る」かコントローラーの L1 + R1 + CREATE でメニュー、L1 + R1 + OPTIONS で終わり',
  choose: '登録する PS5 を選んでください',
  noneFound: 'PS5 が見つかりません。電源とネットワークを確かめてください',
  pin: 'PS5 に出ている8桁の番号',
  pinWhere: 'PS5 の 設定 → システム → リモートプレイ → 機器をリンク',
  registering: '登録しています…',
  registered: (name: string) => `${name} を登録しました`,
  account: 'PSN のアカウント番号',
  accountWhere:
    '最大20桁の数字です（オンライン ID ではありません）。Android 版か tools/psn_account_id.py で調べられます。くわしくは README へ。パスワードは要りません。',
  accountWrong: 'アカウント番号ではないようです',
  accountChange: 'アカウント番号を入れ直す',
  next: '次へ',
  erase: '消す',
  connecting: 'PS5 につないでいます',
  find: 'PS5 を探す',
  wake: 'PS5 を起こす',
  connect: '接続する',
  picture: '映像を受け取る',
  atHome: '家の中',
  busy: '家の中・回線が混んでいるので画質を下げています',
  adjusting: '画質を整えています…',
  meter: '通信量をいつも小さく出す',
  yes: 'オン',
  no: 'オフ',
  again: 'もう一度探す',
  keep: '続ける',
  stop: '遊ぶのを終わる',
  rest: 'PS5 をスタンバイにして終わる',
  create: 'CREATE を押す（スクリーンショット・録画）',
  touchpad: 'タッチパッドの代わりは CREATE。押したまま右スティックで、なぞる操作',
};

const locale = (): string => {
  try {
    return Intl.DateTimeFormat().resolvedOptions().locale;
  } catch {
    return 'en';
  }
};
// As languageOf() in core/src/language.cpp, which takes the name of what's chosen here.
const choose = (name: string): string => {
  const l = name.toLowerCase().replace(/_/g, '-');
  if (l.startsWith('zh')) return !l.includes('hans') && /hant|-tw|-hk|-mo/.test(l) ? 'zh-Hant' : 'zh-Hans';
  if (l.startsWith('pt')) return 'pt-BR';
  const first = l.split('-')[0];
  return first === 'ja' || translations[first] ? first : 'en';
};
export const language = choose(locale());
export const words: Words = language === 'ja' ? ja : translations[language] ?? en;
