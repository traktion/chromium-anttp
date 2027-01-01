// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {Contact} from './anttp_contacts.mojom-webui.js';
import {ContactState, KeyStatus} from './anttp_contacts.mojom-webui.js';
import {getCss} from './contact_card.css.js';
import {getHtml} from './contact_card.html.js';

export class ContactCardElement extends CrLitElement {
  static get is() {
    return 'contact-card';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      contact: {type: Object},
      expanded: {type: Boolean, reflect: true},
      busy: {type: Boolean},
      offline: {type: Boolean},
    };
  }

  accessor contact: Contact = {
    identity: '',
    nickname: null,
    state: ContactState.kKnown,
    notes: null,
    createdMs: 0,
    updatedMs: 0,
    publicKey: '',
    head: '',
    keyStatus: KeyStatus.kUnresolved,
    claims: [],
    resolvedMs: 0,
  };
  accessor expanded: boolean = false;
  accessor busy: boolean = false;
  accessor offline: boolean = false;

  protected hasNickname_(): boolean {
    return Boolean(this.contact.nickname && this.contact.nickname.trim());
  }

  protected displayName_(): string {
    return this.contact.nickname?.trim() || 'Unnamed contact';
  }

  protected isBlocked_(): boolean {
    return this.contact.state === ContactState.kBlocked;
  }

  protected shorten_(value: string, head: number, tail: number): string {
    if (value.length <= head + tail + 1) {
      return value;
    }
    return `${value.slice(0, head)}\u2026${value.slice(-tail)}`;
  }

  protected keyStatusLabel_(): string {
    switch (this.contact.keyStatus) {
      case KeyStatus.kCurrent:
        return 'Key current';
      case KeyStatus.kSuperseded:
        return 'Key rotated';
      case KeyStatus.kCompromised:
        return 'Key compromised';
      case KeyStatus.kUnresolved:
        return 'Key unresolved';
    }
  }

  protected keyStatusClass_(): string {
    switch (this.contact.keyStatus) {
      case KeyStatus.kCurrent:
        return 'key-current';
      case KeyStatus.kSuperseded:
        return 'key-superseded';
      case KeyStatus.kCompromised:
        return 'key-compromised';
      case KeyStatus.kUnresolved:
        return 'key-unresolved';
    }
  }

  protected keyStatusIcon_(): string {
    switch (this.contact.keyStatus) {
      case KeyStatus.kCurrent:
        return 'cr:check-circle';
      case KeyStatus.kSuperseded:
        return 'cr:info';
      case KeyStatus.kCompromised:
        return 'cr:error-filled';
      case KeyStatus.kUnresolved:
        return 'cr:warning-filled';
    }
  }

  protected formatDate_(ms: number): string {
    if (!Number.isFinite(ms) || ms <= 0) {
      return 'Unknown';
    }
    return new Date(ms).toLocaleString();
  }

  protected onHeaderClick_() {
    this.fire('toggle-expand', {
      identity: this.contact.identity,
      expanded: !this.expanded,
    });
  }

  protected onControlsClick_(e: Event) {
    e.stopPropagation();
  }

  protected onExpandButtonExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    if (e.detail.value !== this.expanded) {
      this.fire('toggle-expand', {
        identity: this.contact.identity,
        expanded: e.detail.value,
      });
    }
  }

  protected onMenuClick_(e: Event) {
    this.fire('open-menu', {
      contact: this.contact,
      anchor: e.currentTarget as HTMLElement,
    });
  }

  protected onCopyClick_(e: Event) {
    e.stopPropagation();
    const target = e.currentTarget as HTMLElement;
    this.fire('copy-value', {
      value: target.dataset['copyValue'] || '',
      label: target.dataset['copyLabel'] || 'Value',
    });
  }

  protected onEditClick_() {
    this.fire('edit-contact', this.contact);
  }

  protected onToggleBlockClick_() {
    this.fire('toggle-block', this.contact);
  }

  protected onRefreshClick_() {
    this.fire('refresh-contact', this.contact);
  }

  protected onRemoveClick_() {
    this.fire('remove-contact', this.contact);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'contact-card': ContactCardElement;
  }
}

customElements.define(ContactCardElement.is, ContactCardElement);
