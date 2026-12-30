import type {KeplerTurboModule} from '@amazon-devices/keplerscript-turbomodule-api';
import {TurboModuleRegistry} from '@amazon-devices/keplerscript-turbomodule-api';

export interface Saved {
  account: boolean;
  registered: boolean;
  console: string;
  autoplay: boolean;
  quality: string;
}

export interface FoundConsole {
  name: string;
  address: string;
  awake: boolean;
}

/** stage: what's going on. playing: the picture is on. times: once a second. ended: why it stopped. */
export type EventType = 'stage' | 'playing' | 'times' | 'ended';

export interface RemotePlay extends KeplerTurboModule {
  load(): Saved;
  saveQuality(name: string): void;
  note(text: string): void;
  setListener(listener: (type: EventType, text: string, values: Record<string, number>) => void): void;
  searchConsoles(): Promise<FoundConsole[]>;
  registerConsole(address: string, pin: string): Promise<boolean>;
  play(window: string, hevc: boolean, height: number, fps: number, bitrateKbps: number): void;
  stop(): Promise<boolean>;
  /** Triggers go from 0 to 1, sticks from -1 to 1 with right and down positive. */
  setPad(
    buttons: number, l2: number, r2: number,
    leftX: number, leftY: number, rightX: number, rightY: number,
  ): void;
}

export default TurboModuleRegistry.getEnforcing<RemotePlay>('RemotePlay');
