// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {ContactsPageCallbackRouter, ContactsPageHandlerFactory, ContactsPageHandlerRemote} from './anttp_contacts.mojom-webui.js';

export class ContactsBrowserProxy {
  readonly callbackRouter = new ContactsPageCallbackRouter();
  readonly handler = new ContactsPageHandlerRemote();

  constructor() {
    ContactsPageHandlerFactory.getRemote().createPageHandler(
        this.callbackRouter.$.bindNewPipeAndPassRemote(),
        this.handler.$.bindNewPipeAndPassReceiver());
  }

  static getInstance(): ContactsBrowserProxy {
    return instance || (instance = new ContactsBrowserProxy());
  }
}

let instance: ContactsBrowserProxy|null = null;
