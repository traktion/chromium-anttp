// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {PermissionsAppElement} from './app.js';

export function getHtml(this: PermissionsAppElement) {
  return html`
<cr-toolbar
    page-name="App permissions"
    search-prompt="Filter by origin"
    clear-label="Clear filter"
    @search-changed="${this.onSearchChanged_}">
</cr-toolbar>

<div id="scroll-container">
  <main>
    <p class="page-intro">
      An app that you allow can write to the network, spend from your wallet and
      use your app key, without asking again.
    </p>

    ${this.error_ ? html`
      <div id="error" class="banner error" role="alert">
        <span>${this.error_}</span>
      </div>
    ` : ''}

    <div class="controls">
      <div class="filter-tabs" role="group" aria-label="Filter by state">
        <button class="filter-tab" id="filter-all"
            aria-pressed="${this.stateFilter_ === 'all' ? 'true' : 'false'}"
            @click="${this.onStateFilterClick_}" data-filter="all">
          All (${this.apps_.length})
        </button>
        <button class="filter-tab" id="filter-allowed"
            aria-pressed="${this.stateFilter_ === 'allowed' ? 'true' : 'false'}"
            @click="${this.onStateFilterClick_}" data-filter="allowed">
          Allowed (${this.countByState_('allowed')})
        </button>
        <button class="filter-tab" id="filter-blocked"
            aria-pressed="${this.stateFilter_ === 'blocked' ? 'true' : 'false'}"
            @click="${this.onStateFilterClick_}" data-filter="blocked">
          Blocked (${this.countByState_('blocked')})
        </button>
      </div>
    </div>

    ${this.isEmptyStateShown_() ? html`
      <p id="empty" class="empty-state">
        You haven't allowed or blocked any apps. The browser asks you when an
        app first tries to write.
      </p>
    ` : ''}

    ${this.isNoMatchesShown_() ? html`
      <p id="no-matches" class="empty-state">
        No apps match the current filter.
      </p>
    ` : ''}

    <ul id="apps">
      ${this.filteredApps_.map(item => html`
        <li class="card" data-origin="${item.origin}">
          <div class="card-title-row">
            <span class="origin">${this.originLabel_(item.origin)}</span>
            <div class="badges">
              <span class="badge ${this.badgeClass_(item)}">
                <cr-icon icon="${this.badgeIcon_(item)}"></cr-icon>
                <span class="state">${this.stateText_(item)}</span>
              </span>
            </div>
          </div>
          <div class="actions">
            <cr-button class="allow"
                ?hidden="${this.hideAllow_(item)}"
                ?disabled="${this.isBusy_(item.origin)}"
                data-origin="${item.origin}"
                @click="${this.onAllowClick_}">
              Always allow
            </cr-button>
            <cr-button class="allow-limited"
                ?disabled="${this.isBusy_(item.origin)}"
                data-origin="${item.origin}"
                @click="${this.onAllowLimitedClick_}">
              Allow for 15 minutes
            </cr-button>
            <cr-button class="block"
                ?hidden="${this.hideBlock_(item)}"
                ?disabled="${this.isBusy_(item.origin)}"
                data-origin="${item.origin}"
                @click="${this.onBlockClick_}">
              Block
            </cr-button>
            <cr-button class="remove"
                ?disabled="${this.isBusy_(item.origin)}"
                data-origin="${item.origin}"
                @click="${this.onRemoveClick_}">
              Remove
            </cr-button>
          </div>
        </li>
      `)}
    </ul>

    <p class="page-note">
      If you remove an app, the browser asks you again when it next tries to
      write. An app that you allowed by name is also removed if the name leads
      to other content.
    </p>
  </main>
</div>
`;
}
