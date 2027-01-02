// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
import 'chrome://resources/cr_elements/icons.html.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {App} from './anttp_permissions.mojom-webui.js';
import {AppState, PermissionsPageHandler} from './anttp_permissions.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

const REFRESH_MS = 3000;

// What AntTP calls programs that send no origin, e.g. curl.
const NO_ORIGIN = 'none';

type StateFilter = 'all'|'allowed'|'blocked';

export class PermissionsAppElement extends CrLitElement {
  static get is() {
    return 'permissions-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      apps_: {type: Array},
      filteredApps_: {type: Array},
      error_: {type: String},
      hasLoaded_: {type: Boolean},
      hasListError_: {type: Boolean},
      searchQuery_: {type: String},
      stateFilter_: {type: String},
      busyOrigins_: {type: Object},
    };
  }

  protected accessor apps_: App[] = [];
  protected accessor filteredApps_: App[] = [];
  protected accessor error_: string = '';
  private accessor hasLoaded_: boolean = false;
  private accessor hasListError_: boolean = false;
  private accessor searchQuery_: string = '';
  protected accessor stateFilter_: StateFilter = 'all';
  private accessor busyOrigins_: Set<string> = new Set();

  private handler_ = PermissionsPageHandler.getRemote();
  // Counts the changes made here, so that a list from before one is ignored.
  private changes_ = 0;
  private isRefreshing_ = false;
  private refreshTimer_: number|null = null;
  private onVisibilityChange_ = () => {
    void this.refreshIfVisible_();
  };

  override connectedCallback() {
    super.connectedCallback();
    document.addEventListener('visibilitychange', this.onVisibilityChange_);
    this.refreshTimer_ =
        window.setInterval(() => void this.refreshIfVisible_(), REFRESH_MS);
    void this.refreshIfVisible_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    document.removeEventListener('visibilitychange', this.onVisibilityChange_);
    if (this.refreshTimer_ !== null) {
      window.clearInterval(this.refreshTimer_);
      this.refreshTimer_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changed = changedProperties as Map<PropertyKey, unknown>;
    if (changed.has('apps_') || changed.has('searchQuery_') ||
        changed.has('stateFilter_')) {
      this.filteredApps_ = this.computeFilteredApps_();
    }
  }

  protected originLabel_(origin: string): string {
    return origin === NO_ORIGIN ? 'Programs that send no origin (e.g. curl)' :
                                  origin;
  }

  protected stateText_(app: App): string {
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

  protected badgeClass_(app: App): string {
    if (app.state === AppState.kBlocked) {
      return 'negative state-blocked';
    }
    if (app.expiresInSeconds === null) {
      return 'positive state-allowed';
    }
    return 'warning state-limited';
  }

  protected badgeIcon_(app: App): string {
    if (app.state === AppState.kBlocked) {
      return 'cr:cancel-filled';
    }
    if (app.expiresInSeconds === null) {
      return 'cr:check-circle';
    }
    return 'cr:schedule';
  }

  protected hideAllow_(app: App): boolean {
    const isAllowed = app.state === AppState.kAllowed;
    return app.isShared || (isAllowed && app.expiresInSeconds === null);
  }

  protected hideBlock_(app: App): boolean {
    return app.state === AppState.kBlocked;
  }

  protected isBusy_(origin: string): boolean {
    return this.busyOrigins_.has(origin);
  }

  protected countByState_(state: 'allowed'|'blocked'): number {
    const target = state === 'allowed' ? AppState.kAllowed : AppState.kBlocked;
    return this.apps_.filter(app => app.state === target).length;
  }

  protected isEmptyStateShown_(): boolean {
    return this.hasLoaded_ && !this.hasListError_ && this.apps_.length === 0;
  }

  protected isNoMatchesShown_(): boolean {
    return this.hasLoaded_ && !this.hasListError_ && this.apps_.length > 0 &&
        this.filteredApps_.length === 0;
  }

  protected onSearchChanged_(e: CustomEvent<string>) {
    this.searchQuery_ = e.detail || '';
  }

  protected onStateFilterClick_(e: Event) {
    const button = e.currentTarget as HTMLElement;
    const filter = button.dataset['filter'] as StateFilter|undefined;
    if (filter) {
      this.stateFilter_ = filter;
    }
  }

  protected onAllowClick_(e: Event) {
    const origin = (e.currentTarget as HTMLElement).dataset['origin'];
    if (origin !== undefined) {
      void this.change_(origin, () => this.handler_.allowApp(origin, false));
    }
  }

  protected onAllowLimitedClick_(e: Event) {
    const origin = (e.currentTarget as HTMLElement).dataset['origin'];
    if (origin !== undefined) {
      void this.change_(origin, () => this.handler_.allowApp(origin, true));
    }
  }

  protected onBlockClick_(e: Event) {
    const origin = (e.currentTarget as HTMLElement).dataset['origin'];
    if (origin !== undefined) {
      void this.change_(origin, () => this.handler_.blockApp(origin));
    }
  }

  protected onRemoveClick_(e: Event) {
    const origin = (e.currentTarget as HTMLElement).dataset['origin'];
    if (origin !== undefined) {
      void this.change_(origin, () => this.handler_.removeApp(origin));
    }
  }

  private computeFilteredApps_(): App[] {
    const query = this.searchQuery_.trim().toLowerCase();
    return this.apps_.filter(app => {
      if (this.stateFilter_ === 'allowed' && app.state !== AppState.kAllowed) {
        return false;
      }
      if (this.stateFilter_ === 'blocked' && app.state !== AppState.kBlocked) {
        return false;
      }
      if (!query) {
        return true;
      }
      return app.origin.toLowerCase().includes(query) ||
          this.originLabel_(app.origin).toLowerCase().includes(query);
    });
  }

  private setBusy_(origin: string, busy: boolean) {
    const next = new Set(this.busyOrigins_);
    if (busy) {
      next.add(origin);
    } else {
      next.delete(origin);
    }
    this.busyOrigins_ = next;
  }

  private async change_(
      origin: string, action: () => Promise<{error: string}>) {
    this.setBusy_(origin, true);
    this.changes_++;
    const {error} = await action();
    this.changes_++;
    this.setBusy_(origin, false);
    await this.refresh_();
    // After the refresh, which clears errors.
    if (error) {
      this.error_ = error;
    }
  }

  private async refresh_() {
    const before = this.changes_;
    const {apps, error} = await this.handler_.listApps();
    if (before !== this.changes_) {
      return;
    }
    this.hasLoaded_ = true;
    this.error_ = error;
    if (apps) {
      this.hasListError_ = false;
      this.apps_ = apps;
    } else {
      // What was shown may be wrong by now, and can't be changed.
      this.hasListError_ = true;
      this.apps_ = [];
    }
  }

  // Permissions run out, and can be changed elsewhere. This also reconnects.
  private async refreshIfVisible_() {
    if (this.isRefreshing_ || document.visibilityState !== 'visible') {
      return;
    }
    this.isRefreshing_ = true;
    try {
      await this.refresh_();
    } finally {
      this.isRefreshing_ = false;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'permissions-app': PermissionsAppElement;
  }
}

customElements.define(PermissionsAppElement.is, PermissionsAppElement);
