# AnTTP

Turns Chromium into an `anttp://` browser. Every web request goes through an
AntTP proxy (by default `localhost:18888`), which serves Autonomi content.

## How it works

* **Scheme.** `anttp` is registered as an http-like scheme: standard (host,
  port, path), secure, CORS- and fetch-enabled, with web storage and service
  workers. See `common/anttp_schemes.cc`.
* **Transport.** `browser/anttp_url_loader_factory.cc` sends
  `anttp://host/path` to the network service as `http://host/path` and
  reports redirects back as `anttp://`. Origins, referrers, site-for-cookies
  and isolation info are mapped the same way, so CORS and cookies see one
  consistent http world.
* **Redirects.** `browser/anttp_redirect_interceptor.cc` answers every
  `http://` and `https://` navigation with an internal 307 to the same URL on
  `anttp://`. Typed URLs, links and bookmarks all end up on `anttp://`.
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
  | `--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE localhost` | `--host-resolver-rules` (only added together with the default proxy) |
  | `--disable-quic`, `--disable-background-networking`, `--disable-component-update` | always added |
  | `--force-webrtc-ip-handling-policy=disable_non_proxied_udp` | `--force-webrtc-ip-handling-policy` |
  | `--disable-features=RejectNonCompliantHttpHosts,HttpsUpgrades,NetworkTimeServiceQuerying,AimEnabled` | merged into your list; skipped for features you `--enable-features` |

  `--disable-anttp-defaults` turns all of these off.

  Profile pref defaults (`browser/anttp_prefs.cc`) also change; a user's own
  setting still wins: preloading (preconnect, prefetch, DNS prefetch) is off.

  Command-line proxy settings outrank the OS proxy settings, so the system
  proxy cannot silently override AntTP. Enterprise policy and extensions still
  outrank the command line.

* **Long host names.** Autonomi addresses are 64 hex characters, one more
  than DNS allows in a label. URL parsing accepts them; disabling
  `RejectNonCompliantHttpHosts` lets the HTTP stack send them to the proxy.

## Wiring

Behind the `enable_anttp` GN arg (default true). Embedder hooks in `//chrome`:

| File | Call |
|---|---|
| `chrome/app/chrome_main_delegate.cc` | `anttp::ApplyDefaultSwitches()` |
| `chrome/common/chrome_content_client.cc` | `anttp::RegisterSchemes()` |
| `chrome/browser/chrome_content_browser_client.cc` | factory hooks and `anttp::CreateRedirectInterceptor()` |
| `chrome/browser/profiles/profile_io_data.cc` | `anttp::IsHandledProtocol()` |
| `chrome/browser/browser_process_impl.cc` | `anttp::RegisterWebSafeScheme()` |
| `chrome/browser/prefs/browser_prefs.cc` | `anttp::OverrideProfilePrefDefaults()` |
| `chrome/renderer/chrome_content_renderer_client.cc` | `anttp::RegisterRendererSchemes()` |
| `chrome/browser/ui/startup/bad_flags_prompt.cc` | `anttp::IsDefaultSwitchValue()` (no warning for anttp's own defaults) |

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
* The omnibox still offers http(s) for scheme-less input; the redirect
  interceptor then moves the navigation to `anttp://`.
* An embedded AntTP will replace the proxy hop: only the network factory
  handed to `AnttpURLLoaderFactory` needs to change.
