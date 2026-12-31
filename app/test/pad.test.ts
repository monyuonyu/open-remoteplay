import {applyEvent, Button, type Pad, restingPad, wantsMenu, wantsToLeave} from '../src/pad';

const key = (eventType: string, eventKeyAction: number, vendorId?: number) =>
  ({eventType, eventKeyAction, deviceIdentifier: {vendorId}}) as never;
const axis = (axes: Record<string, number>) => ({eventType: 'axis', axis: axes}) as never;
const after = (...events: never[]): Pad => events.reduce(applyEvent, restingPad);

test('a button goes down and up, and nothing new is the same object', () => {
  const down = after(key('action_btn_a', 0));
  expect(down.buttons).toBe(Button.cross);
  expect(applyEvent(down, key('action_btn_a', 0))).toBe(down);
  expect(applyEvent(down, key('action_btn_a', 1)).buttons).toBe(0);
  expect(applyEvent(down, key('unheard_of', 0))).toBe(down);
});

test("Sony's controllers have the top and left buttons the other way round", () => {
  expect(after(key('btn_x', 0, 0x054c)).buttons).toBe(Button.triangle);
  expect(after(key('btn_x', 0, 0x045e)).buttons).toBe(Button.square);
});

test('a D-pad that is a stick, one direction after another', () => {
  const left = after(axis({dpad_x: -1}));
  expect(left.buttons).toBe(Button.left);
  expect(applyEvent(left, axis({dpad_x: 1})).buttons).toBe(Button.right);
  expect(applyEvent(left, axis({dpad_x: 0})).buttons).toBe(0);
});

test('the position of a trigger outdoes its button', () => {
  expect(after(axis({ABS_Z: 0.4}), key('btn_tl2', 0)).l2).toBe(0.4);
  expect(after(key('btn_tl2', 0)).l2).toBe(1);
});

test('L1, R1 and OPTIONS together leave the game', () => {
  const two = after(key('btn_tl', 0), key('btn_tr', 0));
  expect(wantsToLeave(two)).toBe(false);
  expect(wantsToLeave(applyEvent(two, key('btn_start', 0)))).toBe(true);
});

test('L1, R1 and CREATE together open the menu', () => {
  const two = after(key('btn_tl', 0), key('btn_tr', 0));
  expect(wantsMenu(two)).toBe(false);
  expect(wantsMenu(applyEvent(two, key('btn_select', 0)))).toBe(true);
});
