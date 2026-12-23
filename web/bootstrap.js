/* SPDX-License-Identifier: AGPL-3.0-only */
// The page's own part: isolate it, then load the Progressive Radio client.
(async () => {
  const waiting = document.getElementById('waiting');
  const message = document.getElementById('waiting-message');
  const say = text => {
    waiting.style.display = 'grid';
    if (message) message.textContent = text;
    else waiting.textContent = text;
  };
  try {
    if (!('serviceWorker' in navigator))
      throw new Error(isSecureContext
        ? 'Progressive Radio needs service workers, and this browser has them turned off here: a private window, or a privacy setting or extension, does that. Open Progressive Radio in a normal window, or allow service workers for this site.'
        : 'Progressive Radio needs a secure (HTTPS) page: open it over https://.');

    await Promise.race([
      (async () => {
        await navigator.serviceWorker.register('./worker.js', { scope: './', updateViaCache: 'none' });
        await navigator.serviceWorker.ready;
        if (!navigator.serviceWorker.controller) {
          await new Promise(resolve =>
            navigator.serviceWorker.addEventListener('controllerchange', resolve, { once: true }));
        }
      })(),
      new Promise((_, deny) => setTimeout(
        () => deny(new Error('Progressive Radio could not take its service worker, and it is a service worker that isolates this page -- without one there are no threads to run the client. Allow service workers for this site and reload.')),
        15000)),
    ]);

    if (!crossOriginIsolated) {
      const tries = Number(sessionStorage.getItem('pradio-isolation-reload') || 0);
      if (tries >= 2) {
        sessionStorage.removeItem('pradio-isolation-reload');
        throw new Error('Cross-origin isolation could not be enabled. Please allow service workers for this site and reload. '
          + `(served by the worker: ${navigator.serviceWorker.controller ? 'yes' : 'no'}; ${navigator.userAgent})`);
      }
      sessionStorage.setItem('pradio-isolation-reload', String(tries + 1));
      location.reload();
      return;
    }
    sessionStorage.removeItem('pradio-isolation-reload');

    try {
      await Promise.all([
        document.fonts.load('14px "Open Sans"'),
        document.fonts.load('14px "Noto Sans Arabic"'),
        document.fonts.load('14px "Noto Sans Tifinagh"'),
      ]);
    } catch {
      // The client falls back to its default face when bundled fonts are unavailable.
    }

    const response = await fetch('./build.json', { cache: 'no-store' });
    if (!response.ok) throw new Error('Could not load Progressive Radio. Please reload.');
    const build = await response.json(), base = new URL('./', location.href);
    if (build.version) say(`Starting Progressive Radio… ${build.version}`);
    const asset = name => {
      const url = new URL(name, base);
      url.searchParams.set('v', build.revision);
      return url.href;
    };
    window.Module = {
      locateFile: asset,
      mainScriptUrlOrBlob: asset(build.program + '.js'),
      printErr(text) { console.error(text); },
      onAbort(reason) { say('Progressive Radio could not start: ' + reason); },
      onExit(code) { if (code) say('Progressive Radio could not start. Please reload.'); },
      onRuntimeInitialized() {
        waiting.style.display = 'none';
        window.__pradio_started = true;
        dispatchEvent(new Event('pradio-started'));
      }
    };
    const made = await import(asset(build.program + '.js'));
    const start = made.default ?? made.createProgressiveRadio;
    if (typeof start !== 'function')
      throw new Error('Progressive Radio is not the client it should be. Please reload.');
    await start(window.Module);
  } catch (error) {
    say(error.message || String(error));
  }
})();
