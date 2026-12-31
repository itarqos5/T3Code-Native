'use client';

import { useEffect, useState } from 'react';

// The app opens this page as /connect#<Tailscale sign-in link>. The part after # stays in the
// browser: it is never sent to this website. Only Tailscale's own sign-in links are followed.
function signInLink(hash) {
  try {
    const url = new URL(hash.slice(1));
    const real = url.protocol === 'https:' && url.host === 'login.tailscale.com' &&
      url.pathname.startsWith('/a/') && !url.username && !url.password;
    return real ? url.href : null;
  } catch {
    return null;
  }
}

export default function Connect() {
  const [link, setLink] = useState(undefined);
  useEffect(() => {
    const read = () => setLink(signInLink(window.location.hash));
    read();
    window.addEventListener('hashchange', read);
    return () => window.removeEventListener('hashchange', read);
  }, []);

  return (
    <main className="connect">
      <div className="card" aria-live="polite">
        <div className="wire" aria-hidden="true"><i /><span /><i /></div>
        {link === undefined ? null : link ? (
          <>
            <h1>Add this PC to T3 Connect</h1>
            <p>Next you sign in on Tailscale&rsquo;s own page. Your password is never typed here.</p>
            <a className="go" href={link} rel="noreferrer">Continue to Tailscale</a>
            <p className="warn">
              Only continue if <b>you</b> just pressed Sign in in the app. If someone sent you this
              link, close the page: continuing could add their computer to your network.
            </p>
          </>
        ) : (
          <>
            <h1>Start from the app</h1>
            <p>Open T3 Code Native, choose T3 Connect in the sidebar, turn it on and press Sign in.</p>
          </>
        )}
      </div>
    </main>
  );
}
