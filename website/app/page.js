// Screenshots are of the real app, filled with made-up projects and chats.
function Shot() {
  return (
    <div className="stage">
      <img className="window" src="/app-chat.png" width="1424" height="892"
        alt="T3 Code Native: a list of chats beside a conversation about adding a dark mode" />
      <div className="tile claude">Claude Code</div>
      <div className="tile codex">Codex</div>
      <div className="tile memory"><b>≈ 50 MB</b> idle</div>
    </div>
  );
}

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
            Claude Code, Codex, OpenCode and Antigravity in a Windows app drawn straight to the
            screen. C++ and Skia, with no Electron inside.
          </p>
          <div className="buttons">
            <a className="go" href="#pairing">Pair your PCs</a>
            <a className="quiet" href="https://github.com/itarqos5/T3Code-Native">GitHub repository</a>
          </div>
        </div>
        <Shot />
      </section>

      <p className="shout" aria-label="No Electron. No Node.js.">
        <span>No Electron.</span>
        <span>No Node.js.</span>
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

      <section className="second">
        <h2>Reach your PC from another one</h2>
        <p>T3 Connect is built in. No router settings and nothing else to install.</p>
        <img src="/app-connect.png" width="1424" height="892" loading="lazy"
          alt="The T3 Connect page in the app, with three steps: turn it on, sign in, connect" />
      </section>

      <section className="split">
        <h2>Your chats, where you left them</h2>
        <ul>
          <li><b>Finds running sessions.</b> Claude Code open in a terminal shows up, and you can reply to it from the app.</li>
          <li><b>Reads your history.</b> Conversations from your agents, ready to continue.</li>
          <li><b>Code beside the chat.</b> Diffs and Git, a terminal, a browser preview, pull requests and issues.</li>
          <li><b>Shows your usage.</b> Tokens, plan limits, and what it all would have cost at API prices.</li>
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
