import AppWindow from './window';

const processes = [
  ['T3Native.exe', 'the window', '≈ 35 MB', 'always'],
  ['T3Native.exe --backend', 'runs your agents', '≈ 15 MB', 'always'],
  ['t3net.exe', 'your private network', '—', 'only with T3 Connect on'],
];

const pairing = [
  ['Turn it on', 'Open T3 Connect in the app on both PCs and flip the switch.'],
  ['Sign in', 'Each PC signs in with Tailscale. Nothing changes on your router.'],
  ['Ask and allow', 'Press Connect on one PC. The other asks you: Allow or Deny.'],
];

export default function Home() {
  return (
    <main>
      <section className="hero">
        <div>
          <h1>T3 Code,<br />but <span>native.</span></h1>
          <p>
            Claude Code and Codex in a Windows app drawn straight to the screen. C++ and Skia, with
            no Electron and no browser inside.
          </p>
          <div className="buttons">
            <a className="go" href="#pairing">Pair your PCs</a>
            <a className="quiet" href="#runs">See what it runs</a>
          </div>
        </div>
        <AppWindow />
      </section>

      <p className="shout" aria-label="No Electron. No browser.">
        <span>No Electron.</span>
        <span>No browser.</span>
      </p>

      <figure className="taskman" id="runs">
        <figcaption>Everything it runs</figcaption>
        <table>
          <thead>
            <tr><th>Process</th><th>Job</th><th>Memory, idle</th><th>When</th></tr>
          </thead>
          <tbody>
            {processes.map(([name, job, memory, when]) => (
              <tr key={name}>
                <td>{name}</td><td>{job}</td><td>{memory}</td><td>{when}</td>
              </tr>
            ))}
          </tbody>
        </table>
        <small>Memory figures were measured on one PC and will differ on yours.</small>
      </figure>

      <section className="split">
        <h2>Your chats, where you left them</h2>
        <ul>
          <li><b>Finds running sessions.</b> Claude Code open in a terminal shows up, and you can reply to it from the app.</li>
          <li><b>Reads your history.</b> Claude Code and Codex conversations, ready to continue.</li>
          <li><b>Talk or type.</b> Attach pictures and files, queue messages, approve actions.</li>
        </ul>
      </section>

      <section id="pairing">
        <h2>Pairing two PCs</h2>
        <ol className="steps">
          {pairing.map(([title, text]) => (
            <li key={title}><h3>{title}</h3><p>{text}</p></li>
          ))}
        </ol>
        <p className="note">Pairing works today. Seeing the other PC&rsquo;s chats is still being built.</p>
      </section>
    </main>
  );
}
