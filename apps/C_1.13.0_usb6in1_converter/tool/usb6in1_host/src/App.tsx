import { useState } from "react";
import { DeviceBar } from "./components/DeviceBar";
import { UartTerminal } from "./components/UartTerminal";
import { PwmPanel } from "./components/PwmPanel";
import { SpiPanel } from "./components/SpiPanel";
import { I2cPanel } from "./components/I2cPanel";
import { GpioPanel } from "./components/GpioPanel";
import { CanPanel } from "./components/CanPanel";
import { DiagPanel } from "./components/DiagPanel";
import { useAppStore } from "./store/useAppStore";
import { useUartEvents } from "./hooks/useUartEvents";

type PageKey = "uart" | "spi" | "pwm" | "can" | "i2c" | "gpio" | "diag";

const NAV: { key: PageKey; label: string }[] = [
  { key: "uart", label: "UART" },
  { key: "spi", label: "SPI" },
  { key: "pwm", label: "PWM" },
  { key: "can", label: "CAN" },
  { key: "i2c", label: "I2C" },
  { key: "gpio", label: "GPIO" },
  { key: "diag", label: "诊断" },
];

export default function App() {
  const connected = useAppStore((s) => s.connected);
  const [page, setPage] = useState<PageKey>("uart");

  // Keep the serial receive subscription alive across page switches.
  useUartEvents();

  return (
    <div className="app">
      <DeviceBar />
      <div className="body">
        <aside className="sidebar">
          {NAV.map((item) => (
            <button
              key={item.key}
              className={`nav-item ${page === item.key ? "active" : ""}`}
              onClick={() => setPage(item.key)}
            >
              {item.label}
            </button>
          ))}
        </aside>
        <main className="content">
          {page === "uart" && <UartTerminal />}
          {page === "spi" && <SpiPanel />}
          {page === "pwm" && <PwmPanel />}
          {page === "can" && <CanPanel />}
          {page === "i2c" && <I2cPanel />}
          {page === "gpio" && <GpioPanel />}
          {page === "diag" && <DiagPanel />}
        </main>
      </div>
      <footer className="footer">
        {connected ? "设备已连接" : "未连接设备"} · HPM5361 usb6in1 · VID 0x34B7 PID 0x6FFF
      </footer>
    </div>
  );
}
