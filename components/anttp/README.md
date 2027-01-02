# AnTTP

Turns Chromium into an `anttp://` browser. Every web request goes through an
AntTP proxy (by default `localhost:18888`), which serves Autonomi content.

## How it works

* **Scheme.** `anttp` is registered as an http-like scheme: standard (host
  and path, no port or user info), secure, CORS- and fetch-enabled, with web
  storage and service workers. See `common/anttp_schemes.cc`. AntTP addresses
  content, not network endpoints, so URL parsing drops any port or user info:
  `anttp://host:8080/` opens as `anttp://host/`.
* **Transport.** `browser/anttp_url_loader_factory.cc` sends
  `anttp://host/path` to the network service as `http://host/path` and
  reports redirects back as `anttp://`, without any port. A redirect to
  `http://` on a loopback host (AntTP's own pages, such as
  `http://localhost:18888/swagger-ui/`) keeps its URL, port included. Origins, referrers, site-for-cookies
  and isolation info are mapped the same way, so CORS and cookies see one
  consistent http world.
* **Redirects.** `browser/anttp_redirect_interceptor.cc` answers every
  `http://` and `https://` navigation with an internal 307 to the same URL on
  `anttp://`, minus any port or user info. Typed URLs, links and bookmarks all end up on `anttp://`.
  The exception is `http://` on a loopback host (`localhost`, `127.0.0.0/8`,
  `[::1]`), which stays on `http://` and still goes through the proxy. AntTP's
  own pages, such as `http://127.0.0.1/swagger-ui/`, then see an `http:`
  origin; Swagger UI only resolves OpenAPI 3.1 `$ref`s on http(s) pages.
* **Proxy and leak prevention.** `common/anttp_switches.cc` adds defaults to
  the browser command line at startup. Anything given on the command line
  wins:

  | Default | Skipped when you pass |
  |---|---|
  | `--proxy-server=localhost:18888` | `--proxy-server`, `--no-proxy-server`, `--proxy-pac-url` or `--proxy-auto-detect` |
  | `--proxy-bypass-list=<-loopback>` | `--proxy-bypass-list` (only added together with the default proxy) |
  | `--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE localhost , EXCLUDE 127.0.0.1` | `--host-resolver-rules` (only added together with the default proxy) |
  | `--disable-quic`, `--disable-background-networking`, `--disable-component-update` | always added |
  | `--force-webrtc-ip-handling-policy=disable_non_proxied_udp` | `--force-webrtc-ip-handling-policy` |
  | `--disable-features=RejectNonCompliantHttpHosts,HttpsUpgrades,NetworkTimeServiceQuerying,AimEnabled` | merged into your list; skipped for features you `--enable-features` |

  `--disable-anttp-defaults` turns all of these off.

  Profile pref defaults (`browser/anttp_prefs.cc`) also change; a user's own
  setting still wins: preloading (preconnect, prefetch, DNS prefetch) is off.

* **Omnibox input opens as a host, not a search.** `policy/anttp_policy_provider.cc`
  is a policy provider with the lowest priority. It sets
  `DefaultSearchProviderEnabled=false` at the recommended level, with the
  enterprise-default source. Typed input such as `example` or
  `<64-hex>/index.html` becomes a URL, and the redirect interceptor moves it to
  `anttp://`. A real enterprise policy (mandatory or recommended) wins, and a
  search engine the user picks in Settings wins too. `--enable-anttp-search`
  (or `--disable-anttp-defaults`) keeps search on. A plain pref default isn't
  enough here: the default search manager only honours "disabled" when the
  pref comes from policy. The provider is not counted as machine policy, so
  the browser doesn't show as managed. `chrome://policy` lists the policy with
  the source "Default". The omnibox also accepts host labels over 63
  characters when `RejectNonCompliantHttpHosts` is disabled (one check in
  `components/omnibox/browser/autocomplete_input.cc`), so bare Autonomi
  addresses open instead of being classed as searches.

  Command-line proxy settings outrank the OS proxy settings, so the system
  proxy cannot silently override AntTP. Enterprise policy and extensions still
  outrank the command line.

* **Long host names.** Autonomi addresses are 64 hex characters, one more
  than DNS allows in a label. URL parsing accepts them; disabling
  `RejectNonCompliantHttpHosts` lets the HTTP stack send them to the proxy.

* **Asking before an app may write.** AntTP started with `--app-permissions`
  refuses writes from apps the user hasn't allowed. The page only sees a
  network error, but `AnttpURLLoader` sees the CORS error for `v1.rest.api`.
  `browser/anttp_write_prompter.cc` then looks the app up through AntTP's
  admin API, and if it is undecided asks the user in a dialog on its tab. The
  choice is sent to AntTP, and the user tries again in the app.

  The calls (`browser/anttp_admin_client.cc`) go straight to
  `127.0.0.1:18886`, not through the proxy, from a network context of their
  own. The token is read from AntTP's file for each call, and never leaves the
  browser process. Use `--anttp-admin-port` and `--anttp-admin-token-file` if
  AntTP was given other ones.

  There is one prompt at a time for each app and tab. If the user closes it
  without choosing, it stays away until they open or reload the app; a page
  can't bring it back by reloading itself or by leaving. Another app that is
  opened in the tab can still ask.

* **Managing apps.** `chrome://permissions` is a Lit WebUI page
  (`browser/webui/resources/`) that lists the apps that are allowed or
  blocked, lets you filter by state or origin, and can allow, block or remove
  them. It shares its Chromium `cr_elements` styling and page assets
  (`browser/webui/shared/`) with `chrome://contacts`. The page talks to
  `AnttpPermissionsUI` in the browser process over Mojo, which calls the admin
  API. The page never gets the token, and web pages can't open or frame it. It
  refreshes every few seconds while it is visible, as permissions run out and
  AntTP can restart. Removing an app also undoes a prompt that was dismissed,
  so that the browser asks again.

  `AnttpAdminService` holds a profile's connection to the admin API, for the
  prompt, `chrome://permissions`, and `chrome://contacts`.

* **Managing contacts.** `chrome://contacts` is a Lit WebUI page
  (`browser/webui/contacts/`) backed by `AnttpContactsUI` and
  `AnttpContactsCache`. Contacts are loaded when a profile starts and watched
  via `GET /contacts?after=<revision>` so every open tab stays in sync and
  other browser-process features can look up signers synchronously. Nicknames
  are checked for exact and visually confusable lookalikes (`anttp_nickname_check.cc`),
  claims are shown as untrusted plain text without links, and
  `chrome://contacts/?identity=<address>` expands an existing contact or offers
  to add an unknown one.

## Wiring

Behind the `enable_anttp` GN arg (default true). Embedder hooks in `//chrome`:

| File | Call |
|---|---|
| `chrome/app/chrome_main_delegate.cc` | `anttp::ApplyDefaultSwitches()` |
| `chrome/common/chrome_content_client.cc` | `anttp::RegisterSchemes()` |
| `chrome/browser/chrome_content_browser_client.cc` | factory hooks and `anttp::CreateRedirectInterceptor()` |
| `chrome/browser/profiles/profile_io_data.cc` | `anttp::IsHandledProtocol()` |
| `chrome/browser/browser_process_impl.cc` | `anttp::RegisterWebSafeScheme()`, `anttp::RegisterPermissionsPage()` and `anttp::RegisterContactsPage()` |
| `chrome/browser/profiles/profile_impl.cc` | `anttp::StartContactsCache(this)` |
| `chrome/browser/prefs/browser_prefs.cc` | `anttp::OverrideProfilePrefDefaults()` |
| `chrome/renderer/chrome_content_renderer_client.cc` | `anttp::RegisterRendererSchemes()` |
| `chrome/browser/ui/startup/bad_flags_prompt.cc` | `anttp::IsDefaultSwitchValue()` (no warning for anttp's own defaults) |
| `chrome/browser/policy/chrome_browser_policy_connector.{h,cc}` | `anttp::CreatePolicyProvider()`, added last, plus an `anttp_policy_provider()` accessor |
| `chrome/browser/policy/profile_policy_connector.cc` | adds `anttp_policy_provider()` to the profile's providers |

The files of `chrome://permissions` and `chrome://contacts` are listed in
`chrome/chrome_paks.gni`, which packs them, and
`tools/gritsettings/resource_ids.spec`, which gives them IDs.

One `//components/omnibox` change: `autocomplete_input.cc` treats long host
labels as valid when `RejectNonCompliantHttpHosts` is disabled.

One `//net` change: `net::CookieMonster::AddDefaultCookieableScheme()`, which
`anttp::RegisterSchemes()` calls so `document.cookie` works on `anttp://`
pages. Cookies are shared both ways between JavaScript (`anttp://`) and HTTP
(`http://`).

## Known limitations

* The spellcheck dictionary download (`redirector.gvt1.com`) still runs. It
  goes through the proxy like everything else, and AntTP refuses it.
* The IPv6 reachability probe `connect()`s a UDP socket to
  `[2001:4860:4860::8888]:443`. That only asks the kernel for a route; no
  packet is sent.

* Subresource requests use the trusted browser-process network factory, with
  the initiator checked and isolation info attached here. ORB is not applied.
* There is no prompt for a refused write (AntTP still refuses it) if it comes
  from a service worker or shared worker, which has no tab; if it is a
  `no-cors` request or a form submission, which has no CORS error; if it is
  sent to `http://v1.rest.api`, which `//v1.rest.api` means on an
  `http://localhost` page; or on Android, which has no dialog yet. Apps can
  still be allowed with `anttp apps allow`.
* The text of the prompt and of `chrome://permissions` is only in English, as it
  isn't in a `.grd` file for translation.
* The omnibox still offers http(s) for scheme-less input; the redirect
  interceptor then moves the navigation to `anttp://`.
* An embedded AntTP will replace the proxy hop: only the network factory
  handed to `AnttpURLLoaderFactory` needs to change.
