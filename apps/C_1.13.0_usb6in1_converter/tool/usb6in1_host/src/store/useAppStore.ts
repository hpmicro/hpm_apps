import { create } from "zustand";
import * as deviceApi from "../api/device";
import type { DeviceInfo } from "../types";

interface AppState {
  /** Whether the device is connected (opened + claimed). */
  connected: boolean;
  /** Device info, filled after connecting. */
  device: DeviceInfo | null;
  busy: boolean;
  error: string | null;

  connect: () => Promise<void>;
  disconnect: () => Promise<void>;
  clearError: () => void;
}

export const useAppStore = create<AppState>((set) => ({
  connected: false,
  device: null,
  busy: false,
  error: null,

  connect: async () => {
    set({ busy: true, error: null });
    try {
      const dev = await deviceApi.connect();
      set({ connected: true, device: dev });
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false });
    }
  },

  disconnect: async () => {
    set({ busy: true });
    try {
      await deviceApi.disconnect();
    } catch (e) {
      set({ error: String(e) });
    } finally {
      set({ busy: false, connected: false, device: null });
    }
  },

  clearError: () => set({ error: null }),
}));
