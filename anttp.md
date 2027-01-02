# AnTTP browser changes

This branch (`anttp`) turns Chromium into an `anttp://` browser:

* `anttp://` is a first-class, http-like URL scheme.
* Every `anttp://` request is sent as plain `http://` through an HTTP proxy,
  AntTP, which serves Autonomi content. The default proxy is `localhost:18888`.
* `http://` and `https://` navigations are redirected to `anttp://`.
* No traffic bypasses the proxy: no direct connections, no local DNS lookups,
  no QUIC, and no WebRTC UDP outside the proxy.
* Host labels longer than 63 characters work, for example
  `anttp://subdomain.15df7d1f7cd46d0b1b9f801e79958e1f77c006c84fbe403da710d28690120902/index.html`.

Almost all of the logic is in an add-on component, `components/anttp/`. Core
Chromium only gets one-line hook calls, all behind the `enable_anttp` GN build
argument, plus one small `//net` addition.

Component-level documentation is in `components/anttp/README.md`.

---

## 1. Layout

```
components/anttp/
├── BUILD.gn                 buildflags header, anttp_unittests target
├── buildflags.gni           enable_anttp = true
├── DEPS
├── README.md
├── common/                  used by browser and renderer processes
│   ├── anttp_constants.h    "anttp", "localhost:18888", --disable-anttp-defaults,
│   │                        --enable-anttp-search
│   ├── anttp_url.{h,cc}     anttp <-> http URL / origin / site-for-cookies mapping
│   ├── anttp_schemes.{h,cc} scheme registration (url, content, cookies)
│   ├── anttp_switches.{h,cc} default command-line switches
│   └── *_unittest.cc        13 unit tests
├── browser/                 browser process only
│   ├── anttp_url_loader_factory.{h,cc}   anttp -> http transport + redirects
│   ├── anttp_redirect_interceptor.{h,cc} http(s) -> anttp navigation redirect
│   ├── anttp_content_browser.{h,cc}      glue for ContentBrowserClient hooks
│   ├── anttp_admin.h                     interface to AntTP's admin API
│   ├── anttp_admin_client.{h,cc}         the same, over HTTP with the token
│   ├── anttp_admin_service.{h,cc}        a profile's admin API connection, prompter and contacts cache
│   ├── anttp_contacts_cache.{h,cc}       startup contacts cache and long-poll watcher
│   ├── anttp_nickname_check.{h,cc}       duplicate / lookalike nickname detection (ICU confusables)
│   ├── anttp_direct_network.{h,cc}       network context that uses no proxy
│   ├── anttp_write_prompter.{h,cc}       when to ask about an app that may not write
│   ├── anttp_write_prompt.h, _views.cc   the dialog (_stub.cc on Android)
│   ├── anttp_prefs.{h,cc}                profile pref default overrides
│   └── webui/                            chrome://permissions and chrome://contacts (Lit + Mojo)
├── policy/
│   └── anttp_policy_provider.{h,cc}  lowest-priority policy defaults (no omnibox search)
└── renderer/
    └── anttp_renderer.{h,cc}  Blink scheme registration (fetch, SW, referrer)
```

## 2. Changes to existing files

All the hook calls are wrapped in `#if BUILDFLAG(ENABLE_ANTTP)`.

| File | Change |
|---|---|
| `chrome/app/chrome_main_delegate.cc` | `anttp::ApplyDefaultSwitches()` at the start of `BasicStartupComplete()` (not in renderer-only builds) |
| `chrome/common/chrome_content_client.cc` | `anttp::RegisterSchemes()` in `AddAdditionalSchemes()` |
| `chrome/browser/chrome_content_browser_client.cc` | anttp factory in `CreateNonNetworkNavigationURLLoaderFactory()`, `RegisterNonNetworkSubresourceURLLoaderFactories()`, `RegisterNonNetworkWorkerMainResourceURLLoaderFactories()` and `RegisterNonNetworkServiceWorkerUpdateURLLoaderFactories()`. `anttp::CreateRedirectInterceptor()` is added first in `WillCreateURLLoaderRequestInterceptors()` |
| `chrome/browser/profiles/profile_io_data.cc` | `IsHandledProtocol()` returns true for `anttp` |
| `chrome/browser/browser_process_impl.cc` | `anttp::RegisterWebSafeScheme()`, `anttp::RegisterPermissionsPage()` and `anttp::RegisterContactsPage()` |
| `chrome/browser/profiles/profile_impl.cc` | `anttp::StartContactsCache(this)` in `DoFinalInit()` to load and watch contacts at startup |
| `chrome/browser/prefs/browser_prefs.cc` | `anttp::OverrideProfilePrefDefaults()` at the end of `RegisterProfilePrefs()` |
| `chrome/renderer/chrome_content_renderer_client.cc` | `anttp::RegisterRendererSchemes()` at the start of `RenderThreadStarted()` |
| `chrome/browser/ui/startup/bad_flags_prompt.cc` | Skips the "unsupported command-line flag" warning for anttp's own default `--host-resolver-rules` value (`anttp::IsDefaultSwitchValue()`) |
| `chrome/browser/policy/chrome_browser_policy_connector.{h,cc}` | `anttp::CreatePolicyProvider()` is added last in `CreatePolicyProviders()` (lowest priority), kept in `anttp_provider_` and exposed through `anttp_policy_provider()`. Not counted by `HasMachineLevelPolicies()` |
| `chrome/browser/policy/profile_policy_connector.cc` | `Init()` adds `connector->anttp_policy_provider()` to the profile's providers, because the default search pref is a profile pref |
| `components/omnibox/browser/autocomplete_input.cc` | Typed hosts with labels over 63 characters are classed as URLs (not search queries) when the `RejectNonCompliantHttpHosts` net feature is disabled, as anttp does. Other host rules still apply. No anttp dependency; upstream behaviour is unchanged because the feature is on by default |
| `net/cookies/cookie_monster.{h,cc}` | New `static AddDefaultCookieableScheme()`. The default cookieable scheme list (http, https, ws, wss) was hard-coded and is now a `base::NoDestructor` vector that can be extended |
| `chrome/BUILD.gn`, `chrome/app/BUILD.gn`, `chrome/browser/BUILD.gn`, `chrome/browser/profiles/BUILD.gn`, `chrome/browser/prefs/BUILD.gn`, `chrome/browser/ui/startup/BUILD.gn`, `chrome/browser/policy/BUILD.gn`, `chrome/common/BUILD.gn`, `chrome/renderer/BUILD.gn`, `components/BUILD.gn` | deps on `//components/anttp/...` |
| `chrome/chrome_paks.gni` | packs the files of `chrome://permissions`, `chrome://contacts`, and their shared WebUI assets when `enable_anttp` is set |
| `tools/gritsettings/resource_ids.spec` | ID ranges for those files |
| `third_party/lit/v3_0/BUILD.gn` | allows `chrome://permissions`, `chrome://contacts`, and their shared WebUI styles to depend on Lit |
| `chrome/test/BUILD.gn` | adds `anttp_omnibox_browsertest.cc` to `browser_tests` when `enable_anttp` is set |

Total: 44 files, about 1,600 lines added, most of them in `components/anttp/`.

## 3. Key design points

* **anttp is http with a different name.** The `AnttpURLLoaderFactory` wraps
  the trusted browser-process `URLLoaderFactory` of the storage partition. It
  rewrites the request to `http://`: URL, initiator, referrer,
  site-for-cookies, isolation info, the `Origin` header and the redirect
  chain. On the way back it maps redirects to `anttp://`. The network
  service, proxy resolution, the HTTP cache and cookies all keep working on
  plain `http://`.
* **Redirects restart the request.** The loader reports each server redirect
  to the client as `anttp://`. When the client calls `FollowRedirect()`, it
  starts a new `http://` request. This also turns an `https://` redirect
  target into `http://` through AntTP.
* **Navigation redirect.** For `http(s)://` navigations, the
  `AnttpRedirectInterceptor` returns an internal `307` with
  `Location: anttp://…` and `Non-Authoritative-Reason: AnTTP`. This is the
  same mechanism `HttpsUpgradesInterceptor` uses, and a `307` keeps the
  method and body of POSTs.
* **Proxy defaults are command-line switches.** Proxy precedence is
  policy > extension > command line > system > pref default. Defaults are
  therefore injected as switches, which beat the OS proxy settings, and any
  switch the user passes wins. `--disable-anttp-defaults` turns all of them
  off.
* **Omnibox search is off through a lowest-priority policy.** The default
  search manager only honours "search disabled" when the pref is managed or
  recommended, so a pref default can't do it. `AnttpPolicyProvider` supplies
  `DefaultSearchProviderEnabled=false` at `POLICY_LEVEL_RECOMMENDED` with
  `POLICY_SOURCE_ENTERPRISE_DEFAULT`. Real policy at either level wins, and a
  user-chosen search engine in Settings wins over a recommended value. Typed
  input then becomes a URL, and the redirect interceptor moves it to
  `anttp://`. `--enable-anttp-search` or `--disable-anttp-defaults` keeps
  search on. For bare Autonomi addresses (`<64-hex>/index.html`) to open, the
  omnibox also accepts labels over 63 characters whenever
  `RejectNonCompliantHttpHosts` is disabled; otherwise it would class them
  as search queries and, with search off, open nothing.
* **One swappable transport endpoint.** Only the network factory handed to
  `AnttpURLLoaderFactory::Create()` knows about the proxy hop. Embedding
  AntTP later means swapping that factory.

* **Writes need the user's permission.** When AntTP refuses an app's write
  (`--app-permissions`), the browser asks the user and tells AntTP through its
  private admin API. This needed no changes to core files: `AnttpURLLoader`
  notices the refusal, `AnttpWritePrompter` decides whether to ask, and the
  dialog is a generic `constrained_window::ShowWebModal()`. `AnttpAdmin` is the
  interface to the admin API, which an embedded AntTP can implement with direct
  calls. See `components/anttp/README.md` for the rules and limits.

* **`chrome://permissions` manages which apps may write.** It is built in, so
  that no downloaded code can change permissions. The page is registered with
  `WebUIConfigMap` and its Mojo interface with
  `WebUIBrowserInterfaceBrokerRegistry`, both of which are public, so it needs
  no entry in Chromium's own lists of pages and interface binders.

* **`chrome://contacts` manages known and blocked identities.** It shares
  `AnttpAdmin` and `AnttpAdminService` with `chrome://permissions` and keeps
  the admin token strictly in the browser process. `AnttpContactsCache` loads
  contacts when a profile starts and follows AntTP's long-poll
  `GET /contacts?after=<revision>` endpoint, pushing updates over Mojo to every
  open `chrome://contacts` tab and providing synchronous `FindByIdentity()`
  lookups in the browser process for response-signer checks. Claims are
  rendered strictly as plain text without links, long values such as public
  keys are shortened with copy buttons, `chrome://contacts/?identity=<addr>`
  expands an existing contact or offers to add an unknown one, and
  `anttp_nickname_check` warns on duplicate or visually confusable nicknames
  using ICU confusable skeletons. Changing the default identity filter is
  tracked separately in `#19` (waiting on `traktion/AntTP#364`).

### Default switches

| Default | Skipped when you pass |
|---|---|
| `--proxy-server=localhost:18888` | `--proxy-server`, `--no-proxy-server`, `--proxy-pac-url` or `--proxy-auto-detect` |
| `--proxy-bypass-list=<-loopback>` (removes the implicit loopback bypass) | `--proxy-bypass-list` (only added with the default proxy) |
| `--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE localhost , EXCLUDE 127.0.0.1` (no DNS leaks) | `--host-resolver-rules` (only added with the default proxy) |
| `--disable-quic`, `--disable-background-networking`, `--disable-component-update` | always added |
| `--force-webrtc-ip-handling-policy=disable_non_proxied_udp` | `--force-webrtc-ip-handling-policy` |
| `--disable-features=RejectNonCompliantHttpHosts,HttpsUpgrades,NetworkTimeServiceQuerying,AimEnabled` | merged into your list; a feature you already name in `--enable-features` or `--disable-features` is skipped |

`RejectNonCompliantHttpHosts` is what blocks host labels longer than 63
characters in the HTTP stack, so disabling it allows Autonomi addresses.

Profile pref default: `net.network_prediction_options = 2` (preloading,
preconnect and DNS prefetch off). The user can turn it back on in Settings.

---

## 4. Sequence diagrams

### 4.1 Startup and scheme registration

```mermaid
sequenceDiagram
    autonumber
    participant Main as ChromeMainDelegate
    participant Sw as anttp::ApplyDefaultSwitches
    participant CC as ChromeContentClient
    participant Sch as anttp::RegisterSchemes
    participant CM as net::CookieMonster
    participant BP as BrowserProcessImpl
    participant CPSP as ChildProcessSecurityPolicy
    participant RC as ChromeContentRendererClient
    participant Blink as blink::WebSecurityPolicy

    Main->>Sw: BasicStartupComplete() (browser process only)
    Sw->>Sw: skip if --type or --disable-anttp-defaults
    Sw->>Sw: add proxy, bypass list, resolver rules (if no proxy flag given)
    Sw->>Sw: add QUIC / background / WebRTC switches, merge disable-features
    Main->>CC: AddAdditionalSchemes()
    CC->>Sch: RegisterSchemes(schemes)
    Sch->>Sch: url::AddStandardScheme / AddReferrerScheme / AddWebStorageScheme
    Sch->>CM: AddDefaultCookieableScheme("anttp")
    Sch->>Sch: push onto secure, CORS, service worker and savable schemes
    BP->>CPSP: anttp::RegisterWebSafeScheme()
    Note over RC,Blink: In each renderer process
    RC->>Blink: RenderThreadStarted() -> RegisterRendererSchemes()
    Blink->>Blink: allow fetch API, service workers and referrer for anttp
```

### 4.2 Typing or clicking an `https://` URL

```mermaid
sequenceDiagram
    autonumber
    actor User
    participant Nav as NavigationURLLoader
    participant Int as AnttpRedirectInterceptor
    participant F as AnttpURLLoaderFactory
    participant NS as Network service
    participant P as AntTP proxy :18888

    User->>Nav: navigate https://example/page
    Nav->>Int: MaybeCreateLoader(request)
    Int-->>Nav: internal 307, Location anttp://example/page
    Nav->>Nav: follow redirect (method and body kept)
    Nav->>F: CreateNonNetworkNavigationURLLoaderFactory("anttp")
    F->>NS: GET http://example/page (via trusted factory)
    NS->>P: GET http://example/page (absolute-form, no CONNECT)
    P-->>NS: 200 OK
    NS-->>F: response
    F-->>Nav: response for anttp://example/page
    Nav-->>User: commit anttp://example/page
```

### 4.3 Loading an `anttp://` page and its subresources

```mermaid
sequenceDiagram
    autonumber
    participant R as Renderer (anttp://host origin)
    participant F as AnttpURLLoaderFactory (renderer client)
    participant RFH as RenderFrameHost
    participant L as AnttpURLLoader
    participant NS as Network service (trusted factory)
    participant P as AntTP proxy

    R->>F: CreateLoaderAndStart(anttp://host/data.json)
    F->>F: reject if not anttp, or trusted_params present (bad message)
    F->>F: check request_initiator matches the frame origin
    F->>RFH: get_isolation_info() at request time
    RFH-->>F: IsolationInfo (anttp)
    F->>F: ToTransportRequest: url, initiator, referrer, site_for_cookies, Origin and isolation info mapped to http
    F->>L: new AnttpURLLoader(transport request)
    L->>NS: CreateLoaderAndStart(http://host/data.json)
    NS->>P: GET http://host/data.json
    P-->>NS: 200, Set-Cookie srv=1
    NS->>NS: store cookie for http://host
    NS-->>L: OnReceiveResponse / body
    L-->>R: OnReceiveResponse / body
    Note over R,NS: document.cookie on anttp://host reads the same cookie store because anttp is cookieable
```

### 4.4 A server redirect to `https://`

```mermaid
sequenceDiagram
    autonumber
    participant C as Client (navigation or fetch)
    participant L as AnttpURLLoader
    participant NS as Network service
    participant P as AntTP proxy

    C->>L: start anttp://host/redirect
    L->>NS: GET http://host/redirect
    NS->>P: GET http://host/redirect
    P-->>NS: 302 Location https://host/target
    NS-->>L: OnReceiveRedirect(https://host/target)
    L->>L: map to anttp://host/target, also site_for_cookies and referrer
    L-->>C: OnReceiveRedirect(anttp://host/target)
    C->>L: FollowRedirect()
    L->>L: UpdateHttpRequest, redirect chain, isolation info, count up to 20
    L->>NS: new request GET http://host/target
    NS->>P: GET http://host/target
    P-->>NS: 200 OK
    NS-->>L: response
    L-->>C: response for anttp://host/target
```

### 4.5 Proxy unreachable (no fallback)

```mermaid
sequenceDiagram
    autonumber
    participant B as Browser
    participant NS as Network service
    participant DNS as Host resolver
    participant P as localhost:18888

    B->>NS: GET http://host/ (from anttp://host/)
    NS->>P: TCP connect
    P--xNS: connection refused
    NS->>DNS: (no direct attempt) MAP * to NOTFOUND
    NS-->>B: ERR_PROXY_CONNECTION_FAILED
    Note over NS: Bypass list has no loopback, so only localhost itself is reachable directly
```

### 4.6 Future: AntTP embedded in the browser

```mermaid
sequenceDiagram
    autonumber
    participant R as Renderer
    participant F as AnttpURLLoaderFactory
    participant E as Embedded AntTP factory (future)
    participant A as Autonomi network

    R->>F: CreateLoaderAndStart(anttp://addr/index.html)
    F->>E: same transport request (http://addr/index.html)
    E->>A: fetch Autonomi data
    A-->>E: content
    E-->>F: response
    F-->>R: response
    Note over F,E: Only the factory passed to AnttpURLLoaderFactory::Create() changes
```

---

## 5. Testing done

* **Unit tests:** `anttp_unittests` (also part of `components_unittests`),
  22/22 passing. They cover URL, origin and site-for-cookies mapping, the
  merging of default switches, and the policy provider (its bundle, opt-out
  switches, and that real mandatory or recommended policy wins).
* **Browser tests:** `chrome/browser/anttp/anttp_omnibox_browsertest.cc`
  (in `browser_tests` when `enable_anttp` is set): typed `example` and
  `<64-hex>/index.html` end on `anttp://`, a user-chosen engine turns search
  back on, and `--disable-anttp-defaults` / `--enable-anttp-search` keep
  search. `AutocompleteInputTest.InputTypeWithLongLabels` covers the
  omnibox long-label rule (in `components_unittests`).
* **Write permission:** `anttp_write_refusal_browsertest.cc` covers noticing a
  refusal with and without a preflight, and from workers.
  `anttp_write_prompt_browsertest.cc` covers each choice, trying again,
  dismissing, a failure to save, a wrong token and AntTP not running. Also
  checked by hand on Linux with a real AntTP (`--app-permissions`).
* **Permissions page:** `anttp_permissions_page_browsertest.cc` covers listing,
  filtering, and changing apps, shared WebUI components/assets, reconnecting,
  errors, asking again about a removed app, and that web pages can't open the
  page and it never gets the token.
* **Contacts page:** `anttp_contacts_page_browsertest.cc` covers listing,
  ordering, filtering (nickname, address, notes, claims and state), expanding
  cards with plain-text untrusted claims and copy buttons, adding/editing/
  blocking/removing with live updates across open tabs, lookalike nickname
  warnings, `?identity=<addr>` deep links, offline reconnect, and page/token
  isolation. Unit tests cover `AnttpAdminClient` contact calls,
  `AnttpContactsCache` watch/backoff/lookup, and `anttp_nickname_check`.
* **End-to-end (headless Chrome against a stand-in proxy):**
  * a 64-character host label loads; its origin is `anttp://…`, it is a
    secure context, and localStorage works
  * images and `fetch()` work, including a fetch redirected to `https://`,
    which is fetched as `http://`
  * cookies are shared both ways between JavaScript and HTTP
  * typed `http://` and `https://` URLs, link clicks and form POSTs end on
    `anttp://`, and the POST body is kept
  * no `CONNECT` for site hosts
* **Leak check:** with no flags, under `strace`, the only TCP connections
  were to `127.0.0.1:18888` and `[::1]:18888`. When the proxy refused, the
  page failed with `ERR_PROXY_CONNECTION_FAILED` and made no direct attempt.
* `gn check` passes for all touched targets. The code is formatted with
  `git cl format`.

---

## 6. Outstanding TODO

Tracked in GitHub issue #2 (and #3 for omnibox search).

- [x] **Omnibox search:** disable search by default via an anttp hook, so
      typed input opens as a host (#3). Done with `AnttpPolicyProvider`.
- [ ] **Omnibox:** make scheme-less input and suggestions default to
      `anttp://` instead of relying on the http(s) redirect.
- [ ] **Spellcheck dictionary download:** stop the request to
      `redirector.gvt1.com`. It goes through the proxy and AntTP refuses it,
      but it should not be made at all.
- [ ] **Other Google background services:** audit the remaining services
      (Safe Browsing, sync, sign-in, variations, translate and others) with
      NetLog and switch them off by default.
- [ ] **ORB / security review:** subresources use the trusted
      browser-process factory, with the initiator checked and isolation info
      attached by the anttp code, so ORB is not applied. Decide whether a
      per-frame untrusted factory with the right `URLLoaderFactoryParams` is
      needed.
- [ ] **IPv6 reachability probe:** it `connect()`s a UDP socket to
      `[2001:4860:4860::8888]:443`. No packet is sent, but consider disabling
      it.
- [ ] **Tests:**
  - `net_unittests` for `CookieMonster::AddDefaultCookieableScheme()`
  - unit tests for `AnttpURLLoaderFactory` and `AnttpRedirectInterceptor`
    (redirect mapping, POST body, redirect limit, initiator checks)
  - a `browser_tests` suite covering the end-to-end scenarios
  - run the existing `browser_tests` and `net_unittests` to check for
    regressions
- [ ] **WebSockets:** `ws://` and `wss://` are not mapped. Decide whether an
      `anttp`-based WebSocket scheme is needed, or block them.
- [ ] **Downloads, Save Page As, view-source, DevTools and printing:** check
      these behave correctly on `anttp://` pages.
- [ ] **Enterprise policy and extensions:** both can still override the
      proxy. Decide whether that is acceptable or should be locked down.
- [ ] **Branding and UI:** the security indicator for `anttp://`, the
      product name and the default New Tab page.
- [ ] **Embed AntTP:** replace the proxy hop with an in-process (or
      utility-process) AntTP `URLLoaderFactory` passed to
      `AnttpURLLoaderFactory::Create()`.
- [ ] **Upstreamability:** if the `//net` change should be upstreamed, turn
      it into a cleaner `CookieMonster` or `CookieSettings` extension point.
