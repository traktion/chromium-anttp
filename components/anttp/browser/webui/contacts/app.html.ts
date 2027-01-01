// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ContactsAppElement} from './app.js';

export function getHtml(this: ContactsAppElement) {
  return html`
<cr-toolbar
    page-name="Contacts"
    search-prompt="Filter by nickname, address, notes or claims"
    clear-label="Clear filter"
    @search-changed="${this.onSearchChanged_}">
  <div class="toolbar-actions">
    <cr-button id="refresh-all-button"
        @click="${this.onRefreshAllClick_}"
        ?disabled="${!this.isConnected_() || this.refreshingAll_ ||
                     this.contacts_.length === 0}">
      ${this.refreshingAll_ ? 'Refreshing…' : 'Refresh all'}
    </cr-button>
    <cr-button id="add-contact-button"
        class="action-button"
        @click="${this.onAddClick_}"
        ?disabled="${!this.isConnected_()}">
      Add contact
    </cr-button>
  </div>
</cr-toolbar>

<div id="scroll-container">
  <main>
    ${this.connectionError_ ? html`
      <div id="connection-error" class="banner error" role="alert">
        <span>${this.connectionError_}</span>
      </div>
    ` : ''}

    ${this.actionError_ ? html`
      <div id="action-error" class="banner error" role="alert">
        <span>${this.actionError_}</span>
        <cr-icon-button iron-icon="cr:close"
            aria-label="Dismiss error"
            @click="${this.onDismissActionErrorClick_}">
        </cr-icon-button>
      </div>
    ` : ''}

    <div class="controls">
      <div class="filter-tabs" role="group" aria-label="Filter by state">
        <button class="filter-tab" id="filter-all"
            aria-pressed="${this.stateFilter_ === 'all' ? 'true' : 'false'}"
            @click="${this.onStateFilterClick_}" data-filter="all">
          All (${this.contacts_.length})
        </button>
        <button class="filter-tab" id="filter-known"
            aria-pressed="${this.stateFilter_ === 'known' ? 'true' : 'false'}"
            @click="${this.onStateFilterClick_}" data-filter="known">
          Known (${this.countByState_('known')})
        </button>
        <button class="filter-tab" id="filter-blocked"
            aria-pressed="${this.stateFilter_ === 'blocked' ? 'true' : 'false'}"
            @click="${this.onStateFilterClick_}" data-filter="blocked">
          Blocked (${this.countByState_('blocked')})
        </button>
      </div>

      <label class="sort-control">
        <span>Sort by</span>
        <select id="sort-select" class="md-select"
            .value="${this.sortBy_}"
            @change="${this.onSortChange_}">
          <option value="nickname">Nickname</option>
          <option value="created">Date added</option>
          <option value="updated">Last changed</option>
          <option value="key_status">Key status</option>
        </select>
      </label>
    </div>

    ${this.isConnected_() && this.contacts_.length === 0 ? html`
      <p id="empty-state" class="empty-state">
        You haven't added any contacts yet. Add an identity to recognise it
        when it signs content.
      </p>
    ` : ''}

    ${this.isConnected_() && this.contacts_.length > 0 &&
      this.filteredContacts_.length === 0 ? html`
      <p id="no-matches" class="empty-state">
        No contacts match the current filter.
      </p>
    ` : ''}

    <cr-lazy-list id="contacts-list"
        .items="${this.filteredContacts_}"
        .itemSize="${76}"
        .minViewportHeight="${800}"
        .scrollTarget="${this.scrollTarget_}"
        .template="${(item: unknown) => html`
          <contact-card
              data-identity="${this.asContact_(item).identity}"
              .contact="${this.asContact_(item)}"
              ?expanded="${this.isExpanded_(this.asContact_(item).identity)}"
              ?busy="${this.isBusy_(this.asContact_(item).identity)}"
              ?offline="${!this.isConnected_()}"
              @toggle-expand="${this.onCardToggleExpand_}"
              @open-menu="${this.onCardOpenMenu_}"
              @copy-value="${this.onCardCopyValue_}"
              @edit-contact="${this.onCardEditContact_}"
              @toggle-block="${this.onCardToggleBlock_}"
              @refresh-contact="${this.onCardRefreshContact_}"
              @remove-contact="${this.onCardRemoveContact_}">
          </contact-card>
        `}">
    </cr-lazy-list>
  </main>
</div>

<cr-action-menu id="card-menu" role-description="Contact actions">
  <button class="dropdown-item menu-edit" @click="${this.onMenuEditClick_}">
    Edit
  </button>
  <button class="dropdown-item menu-toggle-block"
      @click="${this.onMenuToggleBlockClick_}">
    ${this.menuTargetIsBlocked_() ? 'Unblock' : 'Block'}
  </button>
  <button class="dropdown-item menu-refresh"
      @click="${this.onMenuRefreshClick_}">
    Refresh
  </button>
  <button class="dropdown-item menu-remove"
      @click="${this.onMenuRemoveClick_}">
    Remove
  </button>
</cr-action-menu>

${this.showEditDialog_ ? html`
  <cr-dialog id="edit-dialog" show-on-attach @close="${this.onEditDialogClose_}">
    <div slot="title">
      ${this.editingIdentity_ ? 'Edit contact' : 'Add contact'}
    </div>
    <div slot="body" class="dialog-body">
      ${!this.editingIdentity_ ? html`
        <cr-input id="input-address"
            label="Identity address (any document in its chain)"
            placeholder="64-character hex address"
            .value="${this.formAddress_}"
            @value-changed="${this.onFormAddressValueChanged_}"
            ?disabled="${this.saving_}"
            autofocus>
        </cr-input>
      ` : html`
        <div class="field-group">
          <span class="field-label">Identity</span>
          <span class="mono-field">${this.editingIdentity_}</span>
        </div>
      `}

      <cr-input id="input-nickname"
          label="${this.isNicknameOptional_() ?
              'Nickname (optional when blocked)' : 'Nickname'}"
          .value="${this.formNickname_}"
          @value-changed="${this.onFormNicknameValueChanged_}"
          ?disabled="${this.saving_}"
          ?autofocus="${Boolean(this.editingIdentity_)}">
      </cr-input>

      ${this.nicknameWarnings_.length > 0 ? html`
        <div id="nickname-warning" class="nickname-warning" role="status">
          ${this.formatNicknameWarning_()}
        </div>
      ` : ''}

      <div class="field-group">
        <label class="field-label" for="input-state">Status</label>
        <select id="input-state" class="md-select"
            .value="${this.formState_}"
            @change="${this.onFormStateChange_}"
            ?disabled="${this.saving_}">
          <option value="known">Known</option>
          <option value="blocked">Blocked</option>
        </select>
      </div>

      <cr-textarea id="input-notes"
          label="Notes (optional)"
          rows="3"
          .value="${this.formNotes_}"
          @value-changed="${this.onFormNotesValueChanged_}"
          ?disabled="${this.saving_}">
      </cr-textarea>

      ${this.dialogError_ ? html`
        <div id="dialog-error" class="dialog-error" role="alert">
          <span>${this.dialogError_}</span>
          ${this.conflictIdentity_ ? html`
            <cr-button id="jump-existing-button"
                @click="${this.onJumpToExistingClick_}">
              Show contact
            </cr-button>
          ` : ''}
        </div>
      ` : ''}
    </div>
    <div slot="button-container">
      <cr-button class="cancel-button"
          @click="${this.onEditCancelClick_}"
          ?disabled="${this.saving_}">
        Cancel
      </cr-button>
      <cr-button id="save-contact-button"
          class="action-button"
          @click="${this.onEditSaveClick_}"
          ?disabled="${this.saving_ || !this.canSaveForm_()}">
        ${this.saving_ ? 'Saving…' : 'Save'}
      </cr-button>
    </div>
  </cr-dialog>
` : ''}

${this.removingContact_ ? html`
  <cr-dialog id="remove-dialog" show-on-attach
      @close="${this.onRemoveDialogClose_}">
    <div slot="title">Remove contact?</div>
    <div slot="body">
      <p>
        Remove
        <strong>${this.displayName_(this.removingContact_)}</strong>?
        This identity will become unknown again.
      </p>
    </div>
    <div slot="button-container">
      <cr-button class="cancel-button"
          @click="${this.onRemoveCancelClick_}"
          ?disabled="${this.saving_}">
        Cancel
      </cr-button>
      <cr-button id="confirm-remove-button"
          class="action-button"
          @click="${this.onRemoveConfirmClick_}"
          ?disabled="${this.saving_}">
        ${this.saving_ ? 'Removing…' : 'Remove'}
      </cr-button>
    </div>
  </cr-dialog>
` : ''}

<cr-toast id="toast" duration="2500">
  <span>${this.toastMessage_}</span>
</cr-toast>
`;
}
