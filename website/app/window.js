// The app's window, drawn here with made-up chats. Not a screenshot.
const chats = [
  ['SH', 'shop', 'Add a dark mode to checkout', 'Working', 'blue'],
  ['GA', 'garden-bot', 'Why does the pump run twice?', 'Approval', 'amber'],
  ['NO', 'notes', 'Sync edits made offline', '12m', ''],
  ['SH', 'shop', 'Write tests for the cart', '1h', ''],
  ['PO', 'portfolio', 'Make the images load faster', '3h', ''],
];

export default function AppWindow() {
  return (
    <div className="stage" role="img" aria-label="The app: a list of chats beside an open conversation">
      <div className="window">
        <aside>
          <strong>T3 <span>Code Native</span></strong>
          <div className="search">Search</div>
          <div className="connect-row">T3 Connect</div>
          {chats.map(([badge, project, title, status, tone]) => (
            <div key={title} className={title === chats[0][2] ? 'chat open' : 'chat'}>
              <span className="badge">{badge}</span>
              <span className="project">{project}</span>
              <span className={`status ${tone}`}>{status}</span>
              <span className="title">{title}</span>
            </div>
          ))}
        </aside>
        <div className="talk">
          <div className="top">shop <span>/</span> Add a dark mode to checkout</div>
          <div className="you">Make checkout follow the system theme.</div>
          <div className="steps-done">Worked for 34s ›</div>
          <p>Checkout now follows Windows. I moved the colors into <code>theme.css</code> and left the logo as it was.</p>
          <p>Both themes pass the existing tests.</p>
          <div className="composer">
            <span>Ask anything. @ files, $ skills, / commands</span>
            <b>↑</b>
          </div>
        </div>
      </div>
      <div className="tile claude">Claude Code</div>
      <div className="tile codex">Codex</div>
      <div className="tile memory"><b>≈ 50 MB</b> idle</div>
    </div>
  );
}
