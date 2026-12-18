// PWM panel state: per-channel edit parameters + firmware status readback.
//
// Hardware model (dual instances): P2=PA26->PWM0, P3=PA27->PWM1, each with
// an independent counter, so freq/duty/invert/enable are per-channel.

import { create } from "zustand";
import * as pwmApi from "../api/pwm";
import type { PwmStatusResp } from "../types";

/** Board PWM channels (P2/P3). */
export const PWM_CH_LABELS = ["P2", "P3"];

/** Per-channel local edit parameters. */
export interface ChEdit {
  freq: string;
  duty: number;
  invert: boolean;
  enable: boolean;
}

/** Default edit parameters (new/unconfigured channel). */
export const DEFAULT_EDIT: ChEdit = {
  freq: "1000000",
  duty: 50,
  invert: false,
  enable: true,
};

function defaultEdits(): Record<number, ChEdit> {
  return { 0: { ...DEFAULT_EDIT }, 1: { ...DEFAULT_EDIT } };
}

interface PwmState {
  /** Firmware PWM clock (Hz, PWM0/PWM1 share clock_mot0). */
  pwmClk: number | null;
  /** Firmware-configured channel status. */
  channels: PwmStatusResp["channels"];
  /** Currently selected channel. */
  ch: number;
  /** Per-channel edit parameters. */
  edits: Record<number, ChEdit>;
  busy: boolean;
  error: string | null;

  setCh: (ch: number) => void;
  setEditFreq: (v: string) => void;
  setEditDuty: (v: number) => void;
  setEditInvert: (v: boolean) => void;
  setEditEnable: (v: boolean) => void;
  /** Read back firmware status and sync edits to the actual config. */
  loadStatus: () => Promise<void>;
  /** Send CONFIG for the current channel. */
  applyConfig: () => Promise<void>;
  /** Change the current channel's duty on the fly (SET_DUTY). */
  updateDuty: () => Promise<void>;
  setError: (msg: string) => void;
  clearError: () => void;
}

export const usePwmStore = create<PwmState>((set, get) => ({
  pwmClk: null,
  channels: [],
  ch: 0,
  edits: defaultEdits(),
  busy: false,
  error: null,

  setCh: (ch) => set({ ch }),

  setEditFreq: (v) =>
    set((s) => ({ edits: { ...s.edits, [s.ch]: { ...(s.edits[s.ch] ?? DEFAULT_EDIT), freq: v } } })),
  setEditDuty: (v) =>
    set((s) => ({ edits: { ...s.edits, [s.ch]: { ...(s.edits[s.ch] ?? DEFAULT_EDIT), duty: v } } })),
  setEditInvert: (v) =>
    set((s) => ({ edits: { ...s.edits, [s.ch]: { ...(s.edits[s.ch] ?? DEFAULT_EDIT), invert: v } } })),
  setEditEnable: (v) =>
    set((s) => ({ edits: { ...s.edits, [s.ch]: { ...(s.edits[s.ch] ?? DEFAULT_EDIT), enable: v } } })),

  loadStatus: async () => {
    set({ busy: true, error: null });
    try {
      const st = await pwmApi.pwmStatus();
      // Sync each channel's edits to the firmware's actual config.
      const newEdits = { ...get().edits };
      for (const c of st.channels) {
        newEdits[c.ch] = { freq: String(c.freq), duty: c.duty, invert: c.invert, enable: c.enabled };
      }
      set({ pwmClk: st.pwm_clk, channels: st.channels, edits: newEdits });
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false });
    }
  },

  applyConfig: async () => {
    const s = get();
    const edit = s.edits[s.ch] ?? DEFAULT_EDIT;
    const freq = Number(edit.freq);
    if (!Number.isFinite(freq) || freq <= 0) {
      set({ error: "频率必须为正整数" });
      return;
    }
    set({ busy: true, error: null });
    try {
      await pwmApi.pwmConfig(s.ch, freq, edit.duty, edit.invert, edit.enable);
      await get().loadStatus();
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false });
    }
  },

  updateDuty: async () => {
    const s = get();
    const edit = s.edits[s.ch] ?? DEFAULT_EDIT;
    set({ busy: true, error: null });
    try {
      await pwmApi.pwmSetDuty(s.ch, edit.duty);
      await get().loadStatus();
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false });
    }
  },

  setError: (msg) => set({ error: msg }),
  clearError: () => set({ error: null }),
}));
