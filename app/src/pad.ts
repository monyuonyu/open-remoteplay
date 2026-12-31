/* eslint-disable no-bitwise -- buttons are bits */
// Turns Vega's controller events into the state of a PS5 controller.
//
// Vega gives controllers it knows names by function ("action_btn_a"). Others,
// the DualSense among them, come with Linux's own names ("btn_a", "ABS_X").

import type {GamepadEvent} from '@amazon-devices/react-native-kepler';

/** As in core/include/rp/session.h. */
export const Button = {
  cross: 1 << 0, circle: 1 << 1, square: 1 << 2, triangle: 1 << 3,
  left: 1 << 4, right: 1 << 5, up: 1 << 6, down: 1 << 7,
  l1: 1 << 8, r1: 1 << 9, l3: 1 << 10, r3: 1 << 11,
  options: 1 << 12, create: 1 << 13, touchpad: 1 << 14, home: 1 << 15,
} as const;

export interface Pad {
  buttons: number;
  l2: number;
  r2: number;
  leftX: number;
  leftY: number;
  rightX: number;
  rightY: number;
}

export const restingPad: Pad = {buttons: 0, l2: 0, r2: 0, leftX: 0, leftY: 0, rightX: 0, rightY: 0};

const buttons: Record<string, number> = {
  action_btn_a: Button.cross, btn_a: Button.cross, btn_south: Button.cross,
  action_btn_b: Button.circle, btn_b: Button.circle, btn_east: Button.circle,
  action_btn_x: Button.square, btn_west: Button.square,
  action_btn_y: Button.triangle, btn_north: Button.triangle,
  dpad_btn_up: Button.up, btn_dpad_up: Button.up,
  dpad_btn_down: Button.down, btn_dpad_down: Button.down,
  dpad_btn_left: Button.left, btn_dpad_left: Button.left,
  dpad_btn_right: Button.right, btn_dpad_right: Button.right,
  left_upper_trigger_btn_tl: Button.l1, btn_tl: Button.l1,
  right_upper_trigger_btn_tr: Button.r1, btn_tr: Button.r1,
  left_stick_btn_thumbl: Button.l3, btn_thumbl: Button.l3,
  right_stick_btn_thumbr: Button.r3, btn_thumbr: Button.r3,
  right_menu_btn_start: Button.options, btn_start: Button.options,
  // The press of the DualSense's touchpad gets as far as Vega's own library in this app. That says "GameController
  // Button 256 Mapping missing" and drops it (OS 2.1). Games need it far more than the button for taking pictures,
  // so that one stands in for it.
  left_menu_btn_select: Button.touchpad, btn_select: Button.touchpad,
  btn_mode: Button.home,
  // For a Vega that passes the press on. Touches it doesn't even take from the controller.
  btn_0: Button.touchpad, btn_misc: Button.touchpad, btn_touch: Button.touchpad, btn_left: Button.touchpad,
};

const SONY = 0x054c;

const buttonOf = (name: string, vendor?: number): number | undefined => {
  // Linux names these two by where they are on an Xbox controller, but on
  // Sony's it calls the top one X.
  if (name === 'btn_x') return vendor === SONY ? Button.triangle : Button.square;
  if (name === 'btn_y') return vendor === SONY ? Button.square : Button.triangle;
  return buttons[name];
};

/** The state after an event; the same object when nothing changed. */
export const applyEvent = (pad: Pad, event: GamepadEvent): Pad => {
  const name = event.eventType.toLowerCase();
  if (name === 'axis') {
    const axes = (event.axis ?? {}) as Record<string, number | undefined>;
    const next = {...pad};
    const take = (names: string[], set: (value: number) => void) => {
      const found = names.find((n) => axes[n] !== undefined);
      if (found) set(axes[found] as number);
    };
    take(['left_stick_x', 'ABS_X'], (v) => (next.leftX = v));
    take(['left_stick_y', 'ABS_Y'], (v) => (next.leftY = v));
    take(['right_stick_x', 'ABS_RX'], (v) => (next.rightX = v));
    take(['right_stick_y', 'ABS_RY'], (v) => (next.rightY = v));
    take(['left_lower_trigger', 'ABS_HAT2Y', 'ABS_Z'], (v) => (next.l2 = v));
    take(['right_lower_trigger', 'ABS_HAT2X', 'ABS_RZ'], (v) => (next.r2 = v));
    // A D-pad that reports itself as a stick gives each direction its own axis.
    take(['dpad_x', 'ABS_HAT0X'], (v) => {
      next.buttons &= ~(Button.left | Button.right);
      if (v < -0.5) next.buttons |= Button.left;
      if (v > 0.5) next.buttons |= Button.right;
    });
    take(['dpad_y', 'ABS_HAT0Y'], (v) => {
      next.buttons &= ~(Button.up | Button.down);
      if (v < -0.5) next.buttons |= Button.up;
      if (v > 0.5) next.buttons |= Button.down;
    });
    const same = (Object.keys(pad) as (keyof Pad)[]).every((k) => pad[k] === next[k]);
    return same ? pad : next;
  }

  const pressed = event.eventKeyAction === 0;
  if (!pressed && event.eventKeyAction !== 1) return pad;
  // Triggers also come as buttons. Controllers with real triggers send their
  // position too, which follows and is more exact.
  if (name === 'left_lower_trigger_btn_tl2' || name === 'btn_tl2')
    return pressed ? (pad.l2 > 0 ? pad : {...pad, l2: 1}) : {...pad, l2: 0};
  if (name === 'right_lower_trigger_btn_tr2' || name === 'btn_tr2')
    return pressed ? (pad.r2 > 0 ? pad : {...pad, r2: 1}) : {...pad, r2: 0};
  const button = buttonOf(name, event.deviceIdentifier?.vendorId);
  if (button === undefined) return pad;
  const next = pressed ? pad.buttons | button : pad.buttons & ~button;
  return next === pad.buttons ? pad : {...pad, buttons: next};
};

const leaving = Button.l1 | Button.r1 | Button.options;
/** Held together, these leave the game, for when the remote isn't at hand. */
export const wantsToLeave = (pad: Pad) => (pad.buttons & leaving) === leaving;

// CREATE stands in for the touchpad, see above.
const menu = Button.l1 | Button.r1 | Button.touchpad;
/** Held together, these open the menu over the game. */
export const wantsMenu = (pad: Pad) => (pad.buttons & menu) === menu;
