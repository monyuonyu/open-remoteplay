import type {KeplerTurboModule} from '@amazon-devices/keplerscript-turbomodule-api';
import {TurboModuleRegistry} from '@amazon-devices/keplerscript-turbomodule-api';

export interface Saved {
  account: boolean;
  registered: boolean;
  console: string;
  /** Which console it is, whatever it's called now. */
  id: string;
  autoplay: boolean;
  quality: string;
  meter: boolean;
}

export interface FoundConsole {
  id: string;
  name: string;
  address: string;
  awake: boolean;
}

/** stage: what's going on, as find, wake, connect or picture. playing: the picture is on. times: once a second. ended: why it stopped. */
export type EventType = 'stage' | 'playing' | 'times' | 'ended';

export interface RemotePlay extends KeplerTurboModule {
  load(): Saved;
  setLanguage(name: string): void;
  /** The number of a PSN account, in decimal. False if it can't be one. */
  saveAccount(number: string): boolean;
  saveMeter(on: boolean): void;
  saveQuality(name: string): void;
  note(text: string): void;
  setListener(listener: (type: EventType, text: string, values: Record<string, number>) => void): void;
  searchConsoles(): Promise<FoundConsole[]>;
  registerConsole(address: string, pin: string): Promise<boolean>;
  play(window: string, hevc: boolean, height: number, fps: number, bitrateKbps: number): void;
  /** stop() will put the console into rest mode first. */
  restAtTheEnd(): void;
  stop(): Promise<boolean>;
  /** Triggers go from 0 to 1, sticks from -1 to 1 with right and down positive. */
  setPad(
    buttons: number, l2: number, r2: number,
    leftX: number, leftY: number, rightX: number, rightY: number,
  ): void;
}

export default TurboModuleRegistry.getEnforcing<RemotePlay>('RemotePlay');
