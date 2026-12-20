
export enum ViewMode {
  DASHBOARD = 'DASHBOARD',
  PATTERN_PREVIEW = 'PATTERN_PREVIEW',
  RETRO_STROBE = 'RETRO_STROBE',
  WIRING = 'WIRING',
  ADVANCED_SETTINGS = 'ADVANCED_SETTINGS',
  IMAGE_LAB = 'IMAGE_LAB',
  LIBRARY = 'LIBRARY'
}

export interface Device {
  id: string;
  name: string;
  ip: string;
  status: string;
  type: 'success' | 'error' | 'info' | 'idle';
  isPlaying: boolean;
  brightness: number;
}

export interface ControlState {
  playing: boolean;
  brightness: number;
  filename: string;
}

export type PowerMode = 'performance' | 'balanced' | 'powersave' | 'ultrasave';

export interface SequenceItem {
  id: string;
  name: string;
  dataUrl: string;
  blob?: Blob;
  duration: number; // ms
  kind?: 'image' | 'pattern'; // default 'image'
  patternId?: number;          // pattern type (0-17) when kind='pattern'
  slot?: number;               // assigned Teensy image slot (set after upload)
}
