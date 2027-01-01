// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_input/cr_input.js';
import 'chrome://resources/cr_elements/cr_lazy_list/cr_lazy_list.js';
import 'chrome://resources/cr_elements/cr_textarea/cr_textarea.js';
import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './contact_card.js';

import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import type {CrToolbarElement} from 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {Contact, NicknameMatch} from './anttp_contacts.mojom-webui.js';
import {ContactsConnectionState, ContactState, KeyStatus} from './anttp_contacts.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {ContactsBrowserProxy} from './contacts_browser_proxy.js';

type StateFilter = 'all'|'known'|'blocked';
type SortOrder = 'nickname'|'created'|'updated'|'key_status';
type FormState = 'known'|'blocked';

function keyStatusRank(status: KeyStatus): number {
  switch (status) {
    case KeyStatus.kCompromised:
      return 0;
    case KeyStatus.kUnresolved:
      return 1;
    case KeyStatus.kSuperseded:
      return 2;
    case KeyStatus.kCurrent:
      return 3;
  }
}

function getIdentityFromUrl(): string {
  const params = new URLSearchParams(window.location.search);
  const fromQuery = (params.get('identity') || '').trim();
  if (fromQuery) {
    return fromQuery;
  }
  return window.location.hash.replace(/^#/, '').trim();
}

export class ContactsAppElement extends CrLitElement {
  static get is() {
    return 'contacts-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      contacts_: {type: Array},
      filteredContacts_: {type: Array},
      connectionState_: {type: Number},
      connectionError_: {type: String},
      actionError_: {type: String},
      searchQuery_: {type: String},
      stateFilter_: {type: String},
      sortBy_: {type: String},
      expandedIdentities_: {type: Object},
      refreshingAll_: {type: Boolean},
      busyIdentity_: {type: String},
      scrollTarget_: {type: Object},

      // Add / Edit dialog state.
      showEditDialog_: {type: Boolean},
      editingIdentity_: {type: String},
      editingHasNickname_: {type: Boolean},
      formAddress_: {type: String},
      formNickname_: {type: String},
      formState_: {type: String},
      formNotes_: {type: String},
      nicknameWarnings_: {type: Array},
      dialogError_: {type: String},
      conflictIdentity_: {type: String},
      saving_: {type: Boolean},

      // Remove dialog and menu state.
      removingContact_: {type: Object},
      menuContact_: {type: Object},
      toastMessage_: {type: String},
    };
  }

  protected accessor contacts_: Contact[] = [];
  protected accessor filteredContacts_: Contact[] = [];
  private accessor connectionState_: ContactsConnectionState =
      ContactsConnectionState.kLoading;
  protected accessor connectionError_: string = '';
  protected accessor actionError_: string = '';
  private accessor searchQuery_: string = '';
  protected accessor stateFilter_: StateFilter = 'all';
  protected accessor sortBy_: SortOrder = 'nickname';
  private accessor expandedIdentities_: Set<string> = new Set();
  protected accessor refreshingAll_: boolean = false;
  private accessor busyIdentity_: string = '';
  protected accessor scrollTarget_: HTMLElement = document.documentElement;

  protected accessor showEditDialog_: boolean = false;
  protected accessor editingIdentity_: string = '';
  private accessor editingHasNickname_: boolean = false;
  protected accessor formAddress_: string = '';
  protected accessor formNickname_: string = '';
  protected accessor formState_: FormState = 'known';
  protected accessor formNotes_: string = '';
  protected accessor nicknameWarnings_: NicknameMatch[] = [];
  protected accessor dialogError_: string = '';
  protected accessor conflictIdentity_: string = '';
  protected accessor saving_: boolean = false;

  protected accessor removingContact_: Contact|null = null;
  private accessor menuContact_: Contact|null = null;
  protected accessor toastMessage_: string = '';

  private proxy_ = ContactsBrowserProxy.getInstance();
  private listenerId_: number|null = null;
  private nicknameCheckSeq_ = 0;
  private pendingDeepLink_: string = '';
  private pendingFocusIdentity_: string = '';
  private boundUrlChange_ = () => this.onUrlChanged_();

  override connectedCallback() {
    super.connectedCallback();
    this.pendingDeepLink_ = getIdentityFromUrl();
    window.addEventListener('popstate', this.boundUrlChange_);
    window.addEventListener('hashchange', this.boundUrlChange_);
    this.listenerId_ =
        this.proxy_.callbackRouter.onContactsUpdated.addListener(
            (contacts: Contact[], state: ContactsConnectionState,
             error: string) => {
              this.onContactsUpdated_(contacts, state, error);
            });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    window.removeEventListener('popstate', this.boundUrlChange_);
    window.removeEventListener('hashchange', this.boundUrlChange_);
    if (this.listenerId_ !== null) {
      this.proxy_.callbackRouter.removeListener(this.listenerId_);
      this.listenerId_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changed = changedProperties as Map<PropertyKey, unknown>;
    if (changed.has('contacts_') || changed.has('searchQuery_') ||
        changed.has('stateFilter_') || changed.has('sortBy_')) {
      this.filteredContacts_ = this.computeFilteredContacts_();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    const container =
        this.shadowRoot.querySelector<HTMLElement>('#scroll-container');
    if (container) {
      this.scrollTarget_ = container;
    }
  }

  private onUrlChanged_() {
    const target = getIdentityFromUrl();
    if (!target) {
      return;
    }
    this.pendingDeepLink_ = target;
    this.maybeHandleDeepLink_();
  }

  private onContactsUpdated_(
      contacts: Contact[], state: ContactsConnectionState, error: string) {
    this.contacts_ = contacts;
    this.connectionState_ = state;
    this.connectionError_ =
        state === ContactsConnectionState.kConnected ? '' : error;

    const present = new Set(contacts.map(c => c.identity));
    let pruned = false;
    const nextExpanded = new Set<string>();
    for (const id of this.expandedIdentities_) {
      if (present.has(id) || id === this.pendingFocusIdentity_) {
        nextExpanded.add(id);
      } else {
        pruned = true;
      }
    }
    if (pruned) {
      this.expandedIdentities_ = nextExpanded;
    }

    if (this.pendingFocusIdentity_ && present.has(this.pendingFocusIdentity_)) {
      const target = this.pendingFocusIdentity_;
      this.pendingFocusIdentity_ = '';
      this.focusContact_(target);
    }

    if (state === ContactsConnectionState.kConnected) {
      this.maybeHandleDeepLink_();
    }
  }

  private maybeHandleDeepLink_() {
    if (!this.pendingDeepLink_ || !this.isConnected_()) {
      return;
    }
    const target = this.pendingDeepLink_;
    this.pendingDeepLink_ = '';
    const lower = target.toLowerCase();
    const match =
        this.contacts_.find(c => c.identity.toLowerCase() === lower);
    if (match) {
      this.focusContact_(match.identity);
    } else {
      this.openAddDialog_(target);
    }
  }

  private focusContact_(identity: string) {
    this.stateFilter_ = 'all';
    this.searchQuery_ = '';
    const toolbar =
        this.shadowRoot.querySelector<CrToolbarElement>('cr-toolbar');
    toolbar?.getSearchField().setValue('');
    const next = new Set(this.expandedIdentities_);
    next.add(identity);
    this.expandedIdentities_ = next;
    this.updateComplete.then(() => {
      const card = this.shadowRoot.querySelector<HTMLElement>(
          `contact-card[data-identity="${CSS.escape(identity)}"]`);
      card?.scrollIntoView({block: 'nearest'});
    });
  }

  private computeFilteredContacts_(): Contact[] {
    const query = this.searchQuery_.trim().toLowerCase();
    const filtered = this.contacts_.filter(contact => {
      if (this.stateFilter_ === 'known' &&
          contact.state !== ContactState.kKnown) {
        return false;
      }
      if (this.stateFilter_ === 'blocked' &&
          contact.state !== ContactState.kBlocked) {
        return false;
      }
      if (!query) {
        return true;
      }
      if (contact.nickname && contact.nickname.toLowerCase().includes(query)) {
        return true;
      }
      if (contact.identity.toLowerCase().includes(query)) {
        return true;
      }
      if (contact.notes && contact.notes.toLowerCase().includes(query)) {
        return true;
      }
      return contact.claims.some(
          claim => claim.value.toLowerCase().includes(query));
    });

    const sorted = [...filtered];
    sorted.sort((a, b) => this.compareContacts_(a, b));
    return sorted;
  }

  private compareContacts_(a: Contact, b: Contact): number {
    switch (this.sortBy_) {
      case 'nickname':
        return this.compareByNickname_(a, b);
      case 'created':
        if (b.createdMs !== a.createdMs) {
          return b.createdMs - a.createdMs;
        }
        return this.compareByNickname_(a, b);
      case 'updated':
        if (b.updatedMs !== a.updatedMs) {
          return b.updatedMs - a.updatedMs;
        }
        return this.compareByNickname_(a, b);
      case 'key_status': {
        const diff = keyStatusRank(a.keyStatus) - keyStatusRank(b.keyStatus);
        return diff !== 0 ? diff : this.compareByNickname_(a, b);
      }
    }
  }

  private compareByNickname_(a: Contact, b: Contact): number {
    const aName = a.nickname?.trim() || '';
    const bName = b.nickname?.trim() || '';
    if (aName && !bName) {
      return -1;
    }
    if (!aName && bName) {
      return 1;
    }
    if (aName && bName) {
      const cmp = aName.localeCompare(bName, undefined, {sensitivity: 'base'});
      if (cmp !== 0) {
        return cmp;
      }
    }
    return a.identity.localeCompare(b.identity);
  }

  protected asContact_(item: unknown): Contact {
    return item as Contact;
  }

  protected isConnected_(): boolean {
    return this.connectionState_ === ContactsConnectionState.kConnected;
  }

  protected isExpanded_(identity: string): boolean {
    return this.expandedIdentities_.has(identity);
  }

  protected isBusy_(identity: string): boolean {
    return this.busyIdentity_ === identity;
  }

  protected displayName_(contact: Contact): string {
    return contact.nickname?.trim() || 'Unnamed contact';
  }

  protected countByState_(state: 'known'|'blocked'): number {
    const target = state === 'known' ? ContactState.kKnown :
                                       ContactState.kBlocked;
    return this.contacts_.filter(c => c.state === target).length;
  }

  protected menuTargetIsBlocked_(): boolean {
    return this.menuContact_?.state === ContactState.kBlocked;
  }

  protected isNicknameOptional_(): boolean {
    // AntTP allows omitting a nickname when adding a blocked contact or editing
    // one that has no nickname, but PUT cannot clear an existing nickname.
    return this.formState_ === 'blocked' && !this.editingHasNickname_;
  }

  protected canSaveForm_(): boolean {
    if (!this.isConnected_()) {
      return false;
    }
    if (!this.editingIdentity_ && !this.formAddress_.trim()) {
      return false;
    }
    if (!this.isNicknameOptional_() && !this.formNickname_.trim()) {
      return false;
    }
    return true;
  }

  protected formatNicknameWarning_(): string {
    if (this.nicknameWarnings_.length === 0) {
      return '';
    }
    const exact = this.nicknameWarnings_.filter(m => m.isExact);
    const similar = this.nicknameWarnings_.filter(m => !m.isExact);
    const parts: string[] = [];
    if (exact.length > 0) {
      const names = exact.map(m => `"${m.nickname}"`).join(', ');
      parts.push(`Another contact already uses the nickname ${names}.`);
    }
    if (similar.length > 0) {
      const names = similar.map(m => `"${m.nickname}"`).join(', ');
      parts.push(`This nickname looks like another contact: ${names}.`);
    }
    return parts.join(' ');
  }

  protected onCardToggleExpand_(
      e: CustomEvent<{identity: string, expanded: boolean}>) {
    const {identity, expanded} = e.detail;
    const next = new Set(this.expandedIdentities_);
    if (expanded) {
      next.add(identity);
    } else {
      next.delete(identity);
    }
    this.expandedIdentities_ = next;
  }

  protected onCardOpenMenu_(
      e: CustomEvent<{contact: Contact, anchor: HTMLElement}>) {
    this.menuContact_ = e.detail.contact;
    const menu = this.shadowRoot.querySelector<CrActionMenuElement>('#card-menu');
    menu?.showAt(e.detail.anchor);
  }

  protected async onCardCopyValue_(
      e: CustomEvent<{value: string, label: string}>) {
    const {value, label} = e.detail;
    if (!value) {
      return;
    }
    try {
      await navigator.clipboard.writeText(value);
      this.showToast_(`${label} copied`);
    } catch {
      this.actionError_ = `Could not copy ${label.toLowerCase()}.`;
    }
  }

  protected onCardEditContact_(e: CustomEvent<Contact>) {
    this.openEditDialog_(e.detail);
  }

  protected onCardToggleBlock_(e: CustomEvent<Contact>) {
    this.toggleBlock_(e.detail);
  }

  protected onCardRefreshContact_(e: CustomEvent<Contact>) {
    this.refreshContact_(e.detail);
  }

  protected onCardRemoveContact_(e: CustomEvent<Contact>) {
    this.openRemoveDialog_(e.detail);
  }

  protected onSearchChanged_(e: CustomEvent<string>) {
    this.searchQuery_ = e.detail;
  }

  protected onStateFilterClick_(e: Event) {
    const target = e.currentTarget as HTMLElement;
    const filter = target.dataset['filter'] as StateFilter;
    if (filter) {
      this.stateFilter_ = filter;
    }
  }

  protected onSortChange_(e: Event) {
    this.sortBy_ = (e.target as HTMLSelectElement).value as SortOrder;
  }

  protected onDismissActionErrorClick_() {
    this.actionError_ = '';
  }

  protected onAddClick_() {
    this.openAddDialog_('');
  }

  private openAddDialog_(prefillAddress: string) {
    this.editingIdentity_ = '';
    this.editingHasNickname_ = false;
    this.formAddress_ = prefillAddress;
    this.formNickname_ = '';
    this.formState_ = 'known';
    this.formNotes_ = '';
    this.nicknameWarnings_ = [];
    this.dialogError_ = '';
    this.conflictIdentity_ = '';
    this.saving_ = false;
    this.showEditDialog_ = true;
  }

  private openEditDialog_(contact: Contact) {
    this.editingIdentity_ = contact.identity;
    this.editingHasNickname_ =
        Boolean(contact.nickname && contact.nickname.trim());
    this.formAddress_ = contact.identity;
    this.formNickname_ = contact.nickname || '';
    this.formState_ =
        contact.state === ContactState.kBlocked ? 'blocked' : 'known';
    this.formNotes_ = contact.notes || '';
    this.nicknameWarnings_ = [];
    this.dialogError_ = '';
    this.conflictIdentity_ = '';
    this.saving_ = false;
    this.showEditDialog_ = true;
    this.checkNickname_(this.formNickname_);
  }

  protected onEditDialogClose_() {
    this.showEditDialog_ = false;
    this.dialogError_ = '';
    this.conflictIdentity_ = '';
    this.nicknameWarnings_ = [];
  }

  protected onEditCancelClick_() {
    this.showEditDialog_ = false;
  }

  protected onFormAddressValueChanged_(e: CustomEvent<{value: string}>) {
    this.formAddress_ = e.detail.value;
    this.dialogError_ = '';
    this.conflictIdentity_ = '';
  }

  protected onFormNicknameValueChanged_(e: CustomEvent<{value: string}>) {
    this.formNickname_ = e.detail.value;
    this.dialogError_ = '';
    this.checkNickname_(this.formNickname_);
  }

  protected onFormStateChange_(e: Event) {
    this.formState_ = (e.target as HTMLSelectElement).value as FormState;
    this.dialogError_ = '';
  }

  protected onFormNotesValueChanged_(e: CustomEvent<{value: string}>) {
    this.formNotes_ = e.detail.value;
  }

  private async checkNickname_(nickname: string) {
    const seq = ++this.nicknameCheckSeq_;
    const trimmed = nickname.trim();
    if (!trimmed) {
      this.nicknameWarnings_ = [];
      return;
    }
    const {matches} = await this.proxy_.handler.checkNickname(
        trimmed, this.editingIdentity_ || null);
    if (seq === this.nicknameCheckSeq_) {
      this.nicknameWarnings_ = matches;
    }
  }

  protected async onEditSaveClick_() {
    if (!this.canSaveForm_() || this.saving_) {
      return;
    }
    this.saving_ = true;
    this.dialogError_ = '';
    this.conflictIdentity_ = '';

    const state = this.formState_ === 'blocked' ? ContactState.kBlocked :
                                                  ContactState.kKnown;
    const trimmedNickname = this.formNickname_.trim();
    const notes = this.formNotes_;

    if (!this.editingIdentity_) {
      const {contact, error, existingIdentity} =
          await this.proxy_.handler.addContact({
            address: this.formAddress_.trim(),
            nickname: trimmedNickname ? trimmedNickname : null,
            state,
            notes: notes.trim() ? notes : null,
          });
      this.saving_ = false;
      if (error || !contact) {
        this.dialogError_ = error || 'Could not add contact.';
        this.conflictIdentity_ = existingIdentity || '';
        return;
      }
      this.showEditDialog_ = false;
      this.showToast_('Contact added');
      if (this.contacts_.some(c => c.identity === contact.identity)) {
        this.focusContact_(contact.identity);
      } else {
        this.pendingFocusIdentity_ = contact.identity;
        const next = new Set(this.expandedIdentities_);
        next.add(contact.identity);
        this.expandedIdentities_ = next;
      }
      return;
    }

    const {contact, error} = await this.proxy_.handler.updateContact({
      identity: this.editingIdentity_,
      nickname: trimmedNickname ? trimmedNickname : null,
      state,
      notes,
    });
    this.saving_ = false;
    if (error || !contact) {
      this.dialogError_ = error || 'Could not update contact.';
      return;
    }
    this.showEditDialog_ = false;
    this.showToast_('Contact saved');
  }

  protected onJumpToExistingClick_() {
    const existing = this.conflictIdentity_;
    this.showEditDialog_ = false;
    if (existing) {
      this.focusContact_(existing);
    }
  }

  private closeCardMenu_() {
    const menu = this.shadowRoot.querySelector<CrActionMenuElement>('#card-menu');
    menu?.close();
  }

  protected onMenuEditClick_() {
    const contact = this.menuContact_;
    this.closeCardMenu_();
    if (contact) {
      this.openEditDialog_(contact);
    }
  }

  protected onMenuToggleBlockClick_() {
    const contact = this.menuContact_;
    this.closeCardMenu_();
    if (contact) {
      this.toggleBlock_(contact);
    }
  }

  protected onMenuRefreshClick_() {
    const contact = this.menuContact_;
    this.closeCardMenu_();
    if (contact) {
      this.refreshContact_(contact);
    }
  }

  protected onMenuRemoveClick_() {
    const contact = this.menuContact_;
    this.closeCardMenu_();
    if (contact) {
      this.openRemoveDialog_(contact);
    }
  }

  private async toggleBlock_(contact: Contact) {
    const nextState = contact.state === ContactState.kBlocked ?
        ContactState.kKnown :
        ContactState.kBlocked;
    if (nextState === ContactState.kKnown &&
        !(contact.nickname && contact.nickname.trim())) {
      this.openEditDialog_(contact);
      this.formState_ = 'known';
      return;
    }
    this.busyIdentity_ = contact.identity;
    this.actionError_ = '';
    const {error} = await this.proxy_.handler.updateContact({
      identity: contact.identity,
      nickname: null,
      state: nextState,
      notes: null,
    });
    this.busyIdentity_ = '';
    if (error) {
      this.actionError_ = error;
    } else {
      this.showToast_(
          nextState === ContactState.kBlocked ? 'Contact blocked' :
                                                'Contact unblocked');
    }
  }

  private async refreshContact_(contact: Contact) {
    this.busyIdentity_ = contact.identity;
    this.actionError_ = '';
    const {error} = await this.proxy_.handler.refreshContact(contact.identity);
    this.busyIdentity_ = '';
    if (error) {
      this.actionError_ = error;
    } else {
      this.showToast_('Contact refreshed');
    }
  }

  protected async onRefreshAllClick_() {
    if (this.refreshingAll_ || !this.isConnected_()) {
      return;
    }
    this.refreshingAll_ = true;
    this.actionError_ = '';
    const {failed, error} = await this.proxy_.handler.refreshAllContacts();
    this.refreshingAll_ = false;
    if (error) {
      this.actionError_ = error;
    } else if (failed.length > 0) {
      this.actionError_ =
          `Refreshed contacts, but ${failed.length} could not be looked up.`;
    } else {
      this.showToast_('All contacts refreshed');
    }
  }

  private openRemoveDialog_(contact: Contact) {
    this.removingContact_ = contact;
  }

  protected onRemoveDialogClose_() {
    this.removingContact_ = null;
  }

  protected onRemoveCancelClick_() {
    this.removingContact_ = null;
  }

  protected async onRemoveConfirmClick_() {
    if (!this.removingContact_ || this.saving_) {
      return;
    }
    this.saving_ = true;
    const identity = this.removingContact_.identity;
    const {error} = await this.proxy_.handler.removeContact(identity);
    this.saving_ = false;
    this.removingContact_ = null;
    if (error) {
      this.actionError_ = error;
    } else {
      this.showToast_('Contact removed');
    }
  }

  private showToast_(message: string) {
    this.toastMessage_ = message;
    const toast = this.shadowRoot.querySelector<CrToastElement>('#toast');
    toast?.show();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'contacts-app': ContactsAppElement;
  }
}

customElements.define(ContactsAppElement.is, ContactsAppElement);
