// Carte « Planning Klereo » pour Home Assistant : grille de 96 quarts d'heure, comme sur le site Klereo Connect.
// Clic : allume / éteint la case (filtration à vitesses : 1, 2, 3… puis éteinte). Majuscule + clic, ou glisser :
// applique la même valeur à toute la plage. « Valider » envoie le planning à la passerelle.
//
// type: custom:klereo-planning-card
// entity: sensor.klereo_kompact_m9_plages_eclairage   (un des plannings de la passerelle)
// name: Éclairage                                     (facultatif)
// speeds: 3                                           (facultatif, filtration : nombre de vitesses de la pompe)
// device: klereo_local_v4_123456                      (facultatif, si plusieurs passerelles)

const SCHEDULES = [
  ["plages_eclairage", "Éclairage"],
  ["plages_filtration", "Filtration"],
  ["plages_auxiliaire_1", "Auxiliaire 1"],
  ["plages_auxiliaire_2", "Auxiliaire 2"],
  ["plages_auxiliaire_3", "Auxiliaire 3"],
  ["plages_auxiliaire_4", "Auxiliaire 4"],
  ["interdiction_filtration", "Interdiction filtration"],
  ["interdiction_chauffage", "Interdiction chauffage"],
  ["planning_ecremage", "Écrémage"],
];
const FORBIDDEN = new Set([6, 7]);
const ACTION = "_set_output_schedule";

function pad(n) {
  return String(n).padStart(2, "0");
}

function quarterText(q) {
  return `${pad(Math.floor(q / 4))}:${pad((q % 4) * 15)}`;
}

// "08:00-12:00,14:00-18:15", "10:00-12:00:2", "Aucune" or raw bytes -> 96 values
export function parseSchedule(text, withSpeed) {
  const out = new Array(96).fill(0);
  const s = (text || "").trim();
  if (!s || /^aucune$/i.test(s)) return out;
  if (/^[0-9a-f]+$/i.test(s) && (s.length === 24 || s.length === 72)) {
    const bytes = s.match(/../g).map((h) => parseInt(h, 16));
    for (let q = 0; q < 96; q++) {
      if (s.length === 24) {
        out[q] = (bytes[q >> 3] >> (q & 7)) & 1;
      } else {
        let v = 0;
        for (let k = 0; k < 3; k++) {
          const bit = q * 3 + k;
          v |= ((bytes[bit >> 3] >> (bit & 7)) & 1) << k;
        }
        out[q] = v;
      }
    }
    return out;
  }
  for (const item of s.split(",")) {
    const m = item.trim().match(/^(\d{1,2}):(\d{2})-(\d{1,2}):(\d{2})(?::(\d))?$/);
    if (!m) return null;
    const start = (+m[1] * 60 + +m[2]) / 15;
    let end = (+m[3] * 60 + +m[4]) / 15;
    if (end <= start) end += 96;
    const v = m[5] !== undefined ? +m[5] : 1;
    for (let q = Math.floor(start); q < Math.ceil(end); q++) out[q % 96] = withSpeed ? v : 1;
  }
  return out;
}

export function formatSchedule(slots, withSpeed) {
  const parts = [];
  let q = 0;
  while (q < 96) {
    const v = slots[q];
    if (!v) {
      q++;
      continue;
    }
    let e = q;
    while (e < 96 && slots[e] === v) e++;
    parts.push(`${quarterText(q)}-${e === 96 ? "24:00" : quarterText(e)}${withSpeed ? ":" + v : ""}`);
    q = e;
  }
  return parts.length ? parts.join(",") : "Aucune";
}

class KlereoPlanningCard extends HTMLElement {
  setConfig(config) {
    if (!config || !config.entity) throw new Error("Indiquez « entity » : un planning de la passerelle Klereo");
    this._config = config;
    const idx = SCHEDULES.findIndex(([suffix]) => config.entity.endsWith(suffix));
    this._schedule = config.schedule !== undefined ? Number(config.schedule) : idx;
    if (!(this._schedule >= 0 && this._schedule <= 8)) throw new Error("Planning inconnu : indiquez « schedule » (0 à 8)");
    this._edit = null;
    this._message = "";
    this._render();
  }

  set hass(hass) {
    const prev = this._hass ? this._hass.states[this._config.entity] : undefined;
    this._hass = hass;
    const cur = hass.states[this._config.entity];
    // The gateway published the schedule confirmed by the M9: what is shown is now the truth
    if (this._sent && prev && cur && prev.state !== cur.state) {
      this._sent = false;
      this._edit = null;
      this._message = "Enregistré dans le coffret";
    }
    // Home Assistant calls this on every change of any entity: redraw only when this card's data changes
    const key = `${cur ? cur.state : ""}|${this._service() || ""}`;
    if (key === this._key && this.shadowRoot) return;
    this._key = key;
    this._render();
  }

  getCardSize() {
    return 5;
  }

  static getStubConfig(hass) {
    const entity = Object.keys(hass.states).find((e) => e.startsWith("sensor.") && e.endsWith("_plages_filtration"));
    return { entity: entity || "sensor.klereo_kompact_m9_plages_filtration" };
  }

  _withSpeed(text) {
    if (this._schedule !== 1) return false;
    if (Number(this._config.speeds) > 1) return true;
    return /:\d(,|$)/.test(text || "");
  }

  _speeds() {
    const n = Number(this._config.speeds);
    return n >= 1 && n <= 4 ? n : 4;
  }

  _service() {
    const services = Object.keys((this._hass.services || {}).esphome || {}).filter((s) => s.endsWith(ACTION));
    if (this._config.device) {
      const want = this._config.device.replace(/-/g, "_") + ACTION;
      return services.includes(want) ? want : null;
    }
    if (services.length === 1) return services[0];
    // Several gateways: the one whose name ends like the device of the entity
    const ent = (this._hass.entities || {})[this._config.entity];
    let dev = ent && (this._hass.devices || {})[ent.device_id];
    if (dev && dev.via_device_id) dev = this._hass.devices[dev.via_device_id] || dev;
    const name = dev ? (dev.name_by_user || dev.name || "").toLowerCase() : "";
    const ids = [this._config.entity.toLowerCase(), name];
    const match = services.filter((s) => {
      const suffix = s.slice(0, -ACTION.length).split("_").pop();
      return suffix.length >= 6 && ids.some((t) => t.includes(suffix));
    });
    return match.length === 1 ? match[0] : null;
  }

  _cellValue(slots, q, withSpeed) {
    const v = slots[q];
    if (!withSpeed) return v ? 0 : 1;
    return v >= this._speeds() ? 0 : v + 1;
  }

  _apply(q, value) {
    this._edit[q] = value;
    const cell = this.shadowRoot.querySelector(`[data-q="${q}"]`);
    if (cell) this._paintCell(cell, value);
  }

  _paintCell(cell, v) {
    cell.className = "slot" + (v ? ` on s${v}` : "") + (FORBIDDEN.has(this._schedule) ? " forbid" : "");
    cell.textContent = this._withSpeedNow && v ? v : "";
  }

  _onDown(ev) {
    const q = Number(ev.target.dataset.q);
    if (Number.isNaN(q) || !this._writable) return;
    ev.preventDefault();
    if (!this._edit) this._edit = this._slots.slice();
    if (ev.shiftKey && this._anchor !== undefined && this._lastValue !== undefined) {
      const [a, b] = this._anchor < q ? [this._anchor, q] : [q, this._anchor];
      for (let i = a; i <= b; i++) this._apply(i, this._lastValue);
    } else {
      this._lastValue = this._cellValue(this._edit, q, this._withSpeedNow);
      this._apply(q, this._lastValue);
      this._dragging = true;
    }
    this._anchor = q;
    this._message = "";
    this._updateBar();
  }

  _onMove(ev) {
    if (!this._dragging) return;
    const el = this.shadowRoot.elementFromPoint(ev.clientX, ev.clientY);
    const q = el && el.dataset ? Number(el.dataset.q) : NaN;
    if (!Number.isNaN(q) && this._edit[q] !== this._lastValue) {
      this._apply(q, this._lastValue);
      this._anchor = q;
      this._updateBar();
    }
  }

  async _validate() {
    const service = this._service();
    if (!service || !this._edit) return;
    const slots = formatSchedule(this._edit, this._withSpeedNow);
    this._busy = true;
    this._message = "Envoi…";
    this._updateBar();
    try {
      await this._hass.callService("esphome", service, { schedule: this._schedule, slots });
      this._sent = true;
      this._message = "Envoyé, en attente du coffret…";
      clearTimeout(this._timer);
      this._timer = setTimeout(() => {
        if (this._sent) {
          this._sent = false;
          this._message = "Pas de confirmation du coffret : voyez « Statut Dernière Action »";
          this._render();
        }
      }, 20000);
    } catch (err) {
      this._message = "Refusé : " + ((err && err.message) || err);
    }
    this._busy = false;
    this._render();
  }

  _cancel() {
    this._edit = null;
    this._sent = false;
    this._message = "";
    this._render();
  }

  _clear() {
    this._edit = new Array(96).fill(0);
    this._message = "";
    this._render();
  }

  _updateBar() {
    const root = this.shadowRoot;
    if (!root) return;
    const modified = !!this._edit && formatSchedule(this._edit, this._withSpeedNow) !== formatSchedule(this._slots, this._withSpeedNow);
    root.querySelector("#ok").disabled = !modified || this._busy || !this._writable;
    root.querySelector("#cancel").disabled = !this._edit || this._busy;
    root.querySelector("#clear").disabled = this._busy || !this._writable;
    root.querySelector("#msg").textContent = this._message;
    root.querySelector("#summary").textContent = formatSchedule(this._edit || this._slots, this._withSpeedNow);
  }

  _render() {
    if (!this._config || !this._hass) return;
    if (!this.shadowRoot) this.attachShadow({ mode: "open" });
    const st = this._hass.states[this._config.entity];
    const text = st ? st.state : undefined;
    const unknown = !st || text === "unknown" || text === "unavailable" || text === "";
    this._withSpeedNow = this._withSpeed(text);
    const parsed = unknown ? null : parseSchedule(text, this._withSpeedNow);
    this._slots = parsed || new Array(96).fill(0);
    const service = this._service();
    this._writable = !!parsed && !!service;
    const title =
      this._config.name || (SCHEDULES[this._schedule] || [])[1] || (st && st.attributes.friendly_name) || "Planning";
    let note = "";
    if (unknown) note = "Planning pas encore lu par la passerelle.";
    else if (!parsed) note = "Planning illisible : " + text;
    else if (!service)
      note = "Action « set_output_schedule » introuvable : mettez la passerelle à jour, ou indiquez « device » (plusieurs passerelles).";

    const slots = this._edit || this._slots;
    let grid = "";
    for (let h = 0; h < 24; h += 4) {
      grid += '<div class="row">';
      for (let k = 0; k < 4; k++) grid += `<div class="hour">${h + k}</div>`;
      for (let q = h * 4; q < h * 4 + 16; q++) grid += `<div class="slot" data-q="${q}" title="${quarterText(q)}"></div>`;
      grid += "</div>";
    }
    const legend = this._withSpeedNow
      ? "Clic : vitesse suivante (1, 2… puis arrêt)."
      : FORBIDDEN.has(this._schedule)
        ? "Rouge : interdit. Clic : interdire / autoriser."
        : "Clic : marche / arrêt.";

    this.shadowRoot.innerHTML = `
      <style>
        ha-card { padding: 12px 16px 16px; }
        .head { display: flex; flex-direction: column; gap: 2px; }
        .title { font-size: 1.1em; font-weight: 500; }
        #summary { color: var(--secondary-text-color); font-size: .85em; overflow-wrap: anywhere; }
        .grid { margin-top: 8px; user-select: none; touch-action: none; }
        .row { display: grid; grid-template-columns: repeat(16, 1fr); gap: 2px; margin-bottom: 6px; }
        .hour { grid-column: span 4; font-size: .75em; color: var(--secondary-text-color); }
        .slot { height: 26px; border-radius: 3px; background: var(--divider-color, #ddd); cursor: pointer;
                font-size: .75em; display: flex; align-items: center; justify-content: center; color: #fff; }
        .slot.on { background: var(--primary-color); }
        .slot.on.s2 { background: var(--orange-color, #ff9800); }
        .slot.on.s3 { background: var(--red-color, #f44336); }
        .slot.on.s4 { background: var(--purple-color, #9c27b0); }
        .slot.on.forbid { background: var(--error-color, #db4437); }
        .ro .slot { cursor: default; }
        .help { font-size: .8em; color: var(--secondary-text-color); margin-top: 2px; }
        .note { font-size: .85em; color: var(--warning-color, #ff9800); margin-top: 6px; }
        .bar { display: flex; gap: 8px; align-items: center; margin-top: 10px; flex-wrap: wrap; }
        button { font: inherit; padding: 6px 14px; border-radius: 4px; border: 1px solid var(--divider-color);
                 background: var(--card-background-color); color: var(--primary-text-color); cursor: pointer; }
        button.primary { background: var(--primary-color); color: var(--text-primary-color, #fff); border-color: transparent; }
        button:disabled { opacity: .45; cursor: default; }
        #msg { font-size: .85em; color: var(--secondary-text-color); }
      </style>
      <ha-card>
        <div class="head"><div class="title"></div><div id="summary"></div></div>
        <div class="grid ${this._writable ? "" : "ro"}">${grid}</div>
        <div class="help">${legend} Majuscule + clic ou glisser : toute la plage.</div>
        ${note ? `<div class="note"></div>` : ""}
        <div class="bar">
          <button id="ok" class="primary">Valider</button>
          <button id="cancel">Annuler</button>
          <button id="clear">Tout effacer</button>
          <span id="msg"></span>
        </div>
      </ha-card>`;
    this.shadowRoot.querySelector(".title").textContent = title;
    if (note) this.shadowRoot.querySelector(".note").textContent = note;
    this.shadowRoot.querySelectorAll(".slot").forEach((c) => this._paintCell(c, slots[Number(c.dataset.q)]));
    const g = this.shadowRoot.querySelector(".grid");
    g.addEventListener("pointerdown", (e) => this._onDown(e));
    g.addEventListener("pointermove", (e) => this._onMove(e));
    const stop = () => (this._dragging = false);
    g.addEventListener("pointerup", stop);
    g.addEventListener("pointerleave", stop);
    this.shadowRoot.querySelector("#ok").addEventListener("click", () => this._validate());
    this.shadowRoot.querySelector("#cancel").addEventListener("click", () => this._cancel());
    this.shadowRoot.querySelector("#clear").addEventListener("click", () => this._clear());
    this._updateBar();
  }
}

if (!customElements.get("klereo-planning-card")) customElements.define("klereo-planning-card", KlereoPlanningCard);
window.customCards = window.customCards || [];
if (!window.customCards.some((c) => c.type === "klereo-planning-card")) {
  window.customCards.push({
    type: "klereo-planning-card",
    name: "Planning Klereo",
    description: "Grille des plages horaires du coffret Klereo, comme sur le site Klereo Connect",
  });
}
