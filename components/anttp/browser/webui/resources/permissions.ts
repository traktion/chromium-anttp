// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from 'chrome://resources/js/assert.js';
import {getRequiredElement} from 'chrome://resources/js/util.js';

import type {App} from './anttp_permissions.mojom-webui.js';
import {AppState, PermissionsPageHandler} from './anttp_permissions.mojom-webui.js';

const REFRESH_MS = 3000;

// What AntTP calls programs that send no origin, e.g. curl.
const NO_ORIGIN = 'none';

const handler = PermissionsPageHandler.getRemote();
const rows = new Map<string, HTMLElement>();

// Counts the changes made here, so that a list from before one is ignored.
let changes = 0;
let isRefreshing = false;

function stateText(app: App): string {
  if (app.state === AppState.kBlocked) {
    return 'Blocked';
  }
  if (app.expiresInSeconds === null) {
    return 'Allowed';
  }
  const minutes = Math.ceil(app.expiresInSeconds / 60);
  return minutes <= 1 ? 'Allowed for less than a minute' :
                        `Allowed for ${minutes} more minutes`;
}

function button(row: HTMLElement, name: string): HTMLButtonElement {
  const element = row.querySelector<HTMLButtonElement>(`.${name}`);
  assert(element);
  return element;
}

function showError(text: string) {
  const error = getRequiredElement('error');
  if (error.textContent !== text) {
    error.textContent = text;
  }
  error.hidden = !text;
}

async function change(
    row: HTMLElement, action: () => Promise<{error: string}>) {
  const buttons = row.querySelectorAll('button');
  buttons.forEach(b => b.disabled = true);
  changes++;
  const {error} = await action();
  changes++;
  buttons.forEach(b => b.disabled = false);
  await refresh();
  // After the refresh, which clears errors.
  if (error) {
    showError(error);
  }
}

function createRow(origin: string): HTMLElement {
  const template = getRequiredElement<HTMLTemplateElement>('app-template');
  const row = (template.content.cloneNode(true) as DocumentFragment)
                  .querySelector<HTMLElement>('li');
  assert(row);
  // Always as text, as the address is chosen by the app.
  row.querySelector('.origin')!.textContent = origin === NO_ORIGIN ?
      'Programs that send no origin (e.g. curl)' :
      origin;
  button(row, 'allow').onclick = () =>
      change(row, () => handler.allowApp(origin, false));
  button(row, 'allow-limited').onclick = () =>
      change(row, () => handler.allowApp(origin, true));
  button(row, 'block').onclick = () =>
      change(row, () => handler.blockApp(origin));
  button(row, 'remove').onclick = () =>
      change(row, () => handler.removeApp(origin));
  return row;
}

// Keeps the rows that are already there, so that they don't lose focus.
function render(apps: App[]) {
  const list = getRequiredElement('apps');
  const origins = new Set(apps.map(app => app.origin));
  for (const [origin, row] of rows) {
    if (!origins.has(origin)) {
      row.remove();
      rows.delete(origin);
    }
  }
  apps.forEach((app, index) => {
    let row = rows.get(app.origin);
    if (!row) {
      row = createRow(app.origin);
      rows.set(app.origin, row);
    }
    if (list.children[index] !== row) {
      list.insertBefore(row, list.children[index] || null);
    }
    const isAllowed = app.state === AppState.kAllowed;
    row.querySelector('.state')!.textContent = stateText(app);
    button(row, 'allow').hidden =
        app.isShared || (isAllowed && app.expiresInSeconds === null);
    button(row, 'block').hidden = app.state === AppState.kBlocked;
  });
  getRequiredElement('empty').hidden = apps.length > 0;
}

async function refresh() {
  const before = changes;
  const {apps, error} = await handler.listApps();
  if (before !== changes) {
    return;
  }
  showError(error);
  if (apps) {
    render(apps);
  } else {
    // What was shown may be wrong by now, and can't be changed.
    render([]);
    getRequiredElement('empty').hidden = true;
  }
}

// Permissions run out, and can be changed elsewhere. This also reconnects.
async function refreshIfVisible() {
  if (isRefreshing || document.visibilityState !== 'visible') {
    return;
  }
  isRefreshing = true;
  await refresh();
  isRefreshing = false;
}

document.addEventListener('visibilitychange', refreshIfVisible);
setInterval(refreshIfVisible, REFRESH_MS);
refreshIfVisible();
