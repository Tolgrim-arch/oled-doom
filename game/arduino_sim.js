(() => {
  'use strict';

  const SEND_INTERVAL_MS = 25; // 40 Hz, matching doom_controller.ino
  const CENTER = 512;
  const MAX_ADC = 1023;
  const MAX_LOG_LINES = 6;

  const btnConnect = document.getElementById('btnConnect');
  const btnSimToggle = document.getElementById('btnSimToggle');
  const btnAudioToggle = document.getElementById('btnAudioToggle');
  const statusEl = document.getElementById('status');
  const joyPad = document.getElementById('joyPad');
  const joyKnob = document.getElementById('joyKnob');
  const btnJoySw = document.getElementById('btnJoySw');
  const pinVrxEl = document.getElementById('pinVrx');
  const pinVryEl = document.getElementById('pinVry');
  const pinSwEl = document.getElementById('pinSw');
  const pinBuzzerEl = document.getElementById('pinBuzzer');
  const txLedEl = document.getElementById('txLed');
  const serialMonitorEl = document.getElementById('serialMonitor');

  let audioEnabled = true;
  let buzzerClearTimer = null;

  let simEnabled = false;
  let txTimer = null;
  let txBlinkTimer = null;
  let dragging = false;
  let activePointerId = null;

  let rawX = CENTER;
  let rawY = CENTER;
  let sw = 1; // INPUT_PULLUP: 1 = released, 0 = pressed
  const logLines = [];

  function clamp(val, min, max) {
    return Math.max(min, Math.min(max, val));
  }

  function updateKnobVisual(normX, normY) {
    if (!joyPad || !joyKnob) return;
    const maxOffset = (joyPad.clientWidth - joyKnob.offsetWidth) / 2;
    const dx = normX * maxOffset;
    const dy = normY * maxOffset;
    joyKnob.style.transform = `translate(calc(-50% + ${dx.toFixed(1)}px), calc(-50% + ${dy.toFixed(1)}px))`;
  }

  function updatePinReadouts() {
    if (pinVrxEl) pinVrxEl.textContent = String(rawX).padStart(4, ' ');
    if (pinVryEl) pinVryEl.textContent = String(rawY).padStart(4, ' ');
    if (pinSwEl) {
      pinSwEl.textContent = sw === 0 ? '0 (LOW)' : '1 (HIGH)';
      pinSwEl.classList.toggle('active-low', sw === 0);
    }
    if (btnJoySw) {
      btnJoySw.classList.toggle('pressed', sw === 0);
    }
  }

  function appendSerialLog(line) {
    if (!serialMonitorEl) return;
    logLines.push(line);
    if (logLines.length > MAX_LOG_LINES) {
      logLines.shift();
    }
    serialMonitorEl.textContent = logLines.join('\n');
  }

  function blinkTxLed() {
    if (!txLedEl) return;
    txLedEl.classList.add('on');
    clearTimeout(txBlinkTimer);
    txBlinkTimer = setTimeout(() => {
      txLedEl.classList.remove('on');
    }, 14);
  }

  function transmitFrame() {
    const line = `${rawX},${rawY},${sw}`;
    if (typeof window.parseArduinoLine === 'function') {
      window.parseArduinoLine(line);
    }
    updatePinReadouts();
    appendSerialLog(line);
    blinkTxLed();
  }

  function setJoystickFromPointer(clientX, clientY) {
    if (!joyPad) return;
    const rect = joyPad.getBoundingClientRect();
    const radius = rect.width / 2;
    const cx = rect.left + radius;
    const cy = rect.top + radius;

    let nx = (clientX - cx) / radius;
    let ny = (clientY - cy) / radius;
    const mag = Math.hypot(nx, ny);
    if (mag > 1) {
      nx /= mag;
      ny /= mag;
    }

    rawX = clamp(Math.round(CENTER + nx * 511), 0, MAX_ADC);
    rawY = clamp(Math.round(CENTER + ny * 511), 0, MAX_ADC);
    updateKnobVisual(nx, ny);
    updatePinReadouts();
  }

  function resetJoystickCenter() {
    rawX = CENTER;
    rawY = CENTER;
    updateKnobVisual(0, 0);
    updatePinReadouts();
  }

  function startSimulator() {
    if (simEnabled) return;
    simEnabled = true;
    if (btnSimToggle) {
      btnSimToggle.textContent = 'Simulador Arduino: ON';
      btnSimToggle.classList.add('sim-on');
    }
    if (statusEl) {
      statusEl.textContent = 'Estado: Arduino Simulado (115200 baud · 40 Hz)';
    }
    transmitFrame();
    txTimer = setInterval(transmitFrame, SEND_INTERVAL_MS);
  }

  function stopSimulator() {
    if (!simEnabled) return;
    simEnabled = false;
    clearInterval(txTimer);
    txTimer = null;
    clearTimeout(txBlinkTimer);
    if (txLedEl) txLedEl.classList.remove('on');

    resetJoystickCenter();
    sw = 1;
    updatePinReadouts();

    if (typeof window.parseArduinoLine === 'function') {
      window.parseArduinoLine(`${CENTER},${CENTER},1`);
    }

    if (btnSimToggle) {
      btnSimToggle.textContent = 'Simulador Arduino: OFF';
      btnSimToggle.classList.remove('sim-on');
    }
    if (statusEl) {
      statusEl.textContent = 'Estado: Desconectado (Usa teclado)';
    }
  }

  if (btnSimToggle) {
    btnSimToggle.addEventListener('click', () => {
      if (typeof window.initAudio === 'function') window.initAudio();
      if (simEnabled) stopSimulator();
      else startSimulator();
      btnSimToggle.blur();
    });
  }

  if (btnAudioToggle) {
    btnAudioToggle.addEventListener('click', () => {
      audioEnabled = !audioEnabled;
      btnAudioToggle.textContent = audioEnabled ? 'Buzzer: ON' : 'Buzzer: OFF';
      btnAudioToggle.classList.toggle('sim-on', audioEnabled);
      if (typeof window.setBuzzerEnabled === 'function') {
        window.setBuzzerEnabled(audioEnabled);
      }
      btnAudioToggle.blur();
    });
  }

  window.onBuzzerEvent = (code) => {
    if (!pinBuzzerEl) return;
    clearTimeout(buzzerClearTimer);
    if (code === 'OFF') {
      pinBuzzerEl.textContent = 'MUTED';
      pinBuzzerEl.classList.remove('active-low');
      return;
    }
    pinBuzzerEl.textContent = code;
    pinBuzzerEl.classList.add('active-low');
    if (code !== 'MENU') {
      buzzerClearTimer = setTimeout(() => {
        if (!pinBuzzerEl) return;
        pinBuzzerEl.textContent = audioEnabled ? 'IDLE' : 'MUTED';
        pinBuzzerEl.classList.remove('active-low');
      }, 260);
    }
  };

  if (btnConnect) {
    btnConnect.addEventListener('click', () => {
      if (simEnabled) stopSimulator();
      btnConnect.blur();
    });
  }

  if (joyPad) {
    joyPad.addEventListener('pointerdown', (e) => {
      if (typeof window.initAudio === 'function') window.initAudio();
      dragging = true;
      activePointerId = e.pointerId;
      joyPad.setPointerCapture(e.pointerId);
      setJoystickFromPointer(e.clientX, e.clientY);
    });

    joyPad.addEventListener('pointermove', (e) => {
      if (!dragging || e.pointerId !== activePointerId) return;
      setJoystickFromPointer(e.clientX, e.clientY);
    });

    const endDrag = (e) => {
      if (!dragging || e.pointerId !== activePointerId) return;
      dragging = false;
      activePointerId = null;
      if (joyPad.hasPointerCapture(e.pointerId)) {
        joyPad.releasePointerCapture(e.pointerId);
      }
      resetJoystickCenter();
    };

    joyPad.addEventListener('pointerup', endDrag);
    joyPad.addEventListener('pointercancel', endDrag);
  }

  if (btnJoySw) {
    btnJoySw.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      if (typeof window.initAudio === 'function') window.initAudio();
      btnJoySw.setPointerCapture(e.pointerId);
      sw = 0;
      if (typeof window.setVirtualShoot === 'function') window.setVirtualShoot(true);
      updatePinReadouts();
      if (simEnabled) transmitFrame();
    });

    const releaseSw = (e) => {
      if (sw === 1) return;
      sw = 1;
      if (btnJoySw.hasPointerCapture(e.pointerId)) {
        btnJoySw.releasePointerCapture(e.pointerId);
      }
      if (typeof window.setVirtualShoot === 'function') window.setVirtualShoot(false);
      updatePinReadouts();
      if (simEnabled) transmitFrame();
    };

    btnJoySw.addEventListener('pointerup', releaseSw);
    btnJoySw.addEventListener('pointercancel', releaseSw);
    btnJoySw.addEventListener('lostpointercapture', releaseSw);
    btnJoySw.addEventListener('pointerleave', (e) => {
      if (!btnJoySw.hasPointerCapture(e.pointerId)) releaseSw(e);
    });
    btnJoySw.addEventListener('click', () => btnJoySw.blur());
  }

  resetJoystickCenter();
  startSimulator();
})();
