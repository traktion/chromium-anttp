// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ContactCardElement} from './contact_card.js';

export function getHtml(this: ContactCardElement) {
  return html`
<div class="card" ?expanded="${this.expanded}">
  <div class="card-header" @click="${this.onHeaderClick_}">
    <div class="card-summary">
      <div class="card-title-row">
        <span class="nickname ${this.hasNickname_() ? '' : 'unnamed'}">
          ${this.displayName_()}
        </span>
        <div class="badges">
          <span class="badge ${this.isBlocked_() ? 'state-blocked' : 'state-known'}">
            <cr-icon icon="${this.isBlocked_() ? 'cr:cancel-filled' : 'cr:check-circle'}">
            </cr-icon>
            ${this.isBlocked_() ? 'Blocked' : 'Known'}
          </span>
          <span class="badge ${this.keyStatusClass_()}">
            <cr-icon icon="${this.keyStatusIcon_()}"></cr-icon>
            ${this.keyStatusLabel_()}
          </span>
        </div>
      </div>
      <div class="identity-row">
        <span class="identity-short" title="${this.contact.identity}">
          ${this.shorten_(this.contact.identity, 10, 8)}
        </span>
        <cr-icon-button class="icon-copy-content small-copy copy-identity"
            title="Copy identity address"
            aria-label="Copy identity address"
            data-copy-value="${this.contact.identity}"
            data-copy-label="Identity"
            @click="${this.onCopyClick_}">
        </cr-icon-button>
      </div>
    </div>

    <div class="card-controls" @click="${this.onControlsClick_}">
      <cr-icon-button class="more-actions"
          iron-icon="cr:more-vert"
          title="More actions"
          aria-label="More actions"
          ?disabled="${this.offline || this.busy}"
          @click="${this.onMenuClick_}">
      </cr-icon-button>
      <cr-expand-button
          .expanded="${this.expanded}"
          @expanded-changed="${this.onExpandButtonExpandedChanged_}"
          aria-label="Show contact details">
      </cr-expand-button>
    </div>
  </div>

  <cr-collapse ?opened="${this.expanded}" no-animation>
    ${this.expanded ? html`
      <div class="card-details">
        <dl class="details-grid">
          <dt>Identity (D0)</dt>
          <dd>
            <span class="mono-field detail-identity" title="${this.contact.identity}">
              ${this.shorten_(this.contact.identity, 16, 12)}
              <cr-icon-button class="icon-copy-content small-copy"
                  title="Copy identity"
                  aria-label="Copy identity"
                  data-copy-value="${this.contact.identity}"
                  data-copy-label="Identity"
                  @click="${this.onCopyClick_}">
              </cr-icon-button>
            </span>
          </dd>

          <dt>Public key</dt>
          <dd>
            <span class="mono-field detail-public-key" title="${this.contact.publicKey}">
              ${this.shorten_(this.contact.publicKey, 16, 12)}
              <cr-icon-button class="icon-copy-content small-copy copy-public-key"
                  title="Copy public key"
                  aria-label="Copy public key"
                  data-copy-value="${this.contact.publicKey}"
                  data-copy-label="Public key"
                  @click="${this.onCopyClick_}">
              </cr-icon-button>
            </span>
          </dd>

          <dt>Head document</dt>
          <dd>
            <span class="mono-field detail-head" title="${this.contact.head}">
              ${this.shorten_(this.contact.head, 16, 12)}
              <cr-icon-button class="icon-copy-content small-copy copy-head"
                  title="Copy head document"
                  aria-label="Copy head document"
                  data-copy-value="${this.contact.head}"
                  data-copy-label="Head document"
                  @click="${this.onCopyClick_}">
              </cr-icon-button>
            </span>
          </dd>

          <dt>Key status</dt>
          <dd class="detail-key-status">${this.keyStatusLabel_()}</dd>

          <dt>Claims</dt>
          <dd class="detail-claims">
            <div class="claims-header">
              Claimed by this identity (untrusted)
            </div>
            ${this.contact.claims.length > 0 ? html`
              <ul class="claims-list">
                ${this.contact.claims.map(item => html`
                  <li>
                    <span class="claim-key">${item.key}:</span>
                    <span class="claim-value">${item.value}</span>
                  </li>
                `)}
              </ul>
            ` : html`<span class="muted">None</span>`}
          </dd>

          <dt>Notes</dt>
          <dd class="detail-notes">
            ${this.contact.notes ? html`
              <p class="notes-text">${this.contact.notes}</p>
            ` : html`<span class="muted">None</span>`}
          </dd>

          <dt>Dates</dt>
          <dd class="detail-dates">
            <div>Added: ${this.formatDate_(this.contact.createdMs)}</div>
            <div>Last changed: ${this.formatDate_(this.contact.updatedMs)}</div>
            <div>Last resolved: ${this.formatDate_(this.contact.resolvedMs)}</div>
          </dd>
        </dl>

        <div class="detail-actions">
          <cr-button class="action-edit"
              ?disabled="${this.offline || this.busy}"
              @click="${this.onEditClick_}">
            Edit
          </cr-button>
          <cr-button class="action-toggle-block"
              ?disabled="${this.offline || this.busy}"
              @click="${this.onToggleBlockClick_}">
            ${this.isBlocked_() ? 'Unblock' : 'Block'}
          </cr-button>
          <cr-button class="action-refresh"
              ?disabled="${this.offline || this.busy}"
              @click="${this.onRefreshClick_}">
            ${this.busy ? 'Working…' : 'Refresh'}
          </cr-button>
          <cr-button class="action-remove"
              ?disabled="${this.offline || this.busy}"
              @click="${this.onRemoveClick_}">
            Remove
          </cr-button>
        </div>
      </div>
    ` : ''}
  </cr-collapse>
</div>`;
}
