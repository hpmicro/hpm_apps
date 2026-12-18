// UART receive subscription for the whole app lifetime.
//
// This used to live inside UartTerminal's mount effect, which meant that every
// byte arriving while the user was on another page was dropped: the Rust reader
// keeps consuming the serial port and emitting events, but no listener was
// registered. Logs then looked "frozen/stale" as soon as you switched tabs.
//
// Registering here (App is always mounted) keeps the store fed no matter which
// page is visible; the UART page is now only a view over that store.

import { useEffect } from "react";
import * as uartApi from "../api/uart";
import { useAppStore } from "../store/useAppStore";
import { useUartStore } from "../store/useUartStore";

export function useUartEvents(): void {
  const connected = useAppStore((s) => s.connected);

  useEffect(() => {
    if (!connected) {
      useUartStore.getState().clearReceived();
      return;
    }

    // Under StrictMode the effect runs twice and listen() is async, so the
    // `disposed` flag unregisters the first listener after it registers.
    let disposed = false;
    let unlistenData: (() => void) | null = null;
    let unlistenClosed: (() => void) | null = null;
    let unlistenVerify: (() => void) | null = null;

    uartApi
      .onUartData((bytes) => useUartStore.getState().appendData(bytes))
      .then((u) => {
        if (disposed) u();
        else unlistenData = u;
      });
    uartApi
      .onUartClosed(() => useUartStore.getState().clearReceived())
      .then((u) => {
        if (disposed) u();
        else unlistenClosed = u;
      });
    uartApi
      .onUartVerify((v) => useUartStore.getState().setVerify(v))
      .then((u) => {
        if (disposed) u();
        else unlistenVerify = u;
      });

    return () => {
      disposed = true;
      unlistenData?.();
      unlistenClosed?.();
      unlistenVerify?.();
    };
  }, [connected]);
}
