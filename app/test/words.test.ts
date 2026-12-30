const load = (locale: string) => {
  jest.resetModules();
  jest.spyOn(Intl, 'DateTimeFormat').mockReturnValue({resolvedOptions: () => ({locale})} as never);
  return require('../src/words') as typeof import('../src/words');
};
afterEach(() => jest.restoreAllMocks());

test('Japanese on a Japanese TV, English on any other', () => {
  expect(load('ja-JP').words.play).toBe('遊ぶ');
  expect(load('en-US').words.play).toBe('Play');
  expect(load('fr-FR').words.play).toBe('Play');
});
