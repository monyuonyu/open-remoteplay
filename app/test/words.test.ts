const load = (locale: string) => {
  jest.resetModules();
  jest.spyOn(Intl, 'DateTimeFormat').mockReturnValue({resolvedOptions: () => ({locale})} as never);
  return require('../src/words') as typeof import('../src/words');
};
afterEach(() => jest.restoreAllMocks());

test('Japanese on a Japanese TV, English on any other', () => {
  expect(load('ja-JP').words.play).toBe('遊ぶ');
  expect(load('en-US').words.play).toBe('Play');
  expect(load('ru-RU').words.play).toBe('Play');
});

test('the other languages, by whatever name the system has for them', () => {
  expect(load('fr-FR').words.play).toBe('Jouer');
  expect(load('de').words.registered('PS5-123')).toBe('PS5-123 ist eingerichtet');
  expect(load('zh_TW').language).toBe('zh-Hant');
  expect(load('zh-Hans-HK').language).toBe('zh-Hans');
  expect(load('pt-PT').language).toBe('pt-BR');
});
