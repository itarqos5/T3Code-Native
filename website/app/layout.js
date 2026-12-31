import { Bricolage_Grotesque, Figtree, JetBrains_Mono } from 'next/font/google';
import Link from 'next/link';
import Sky from './sky';
import './globals.css';

const display = Bricolage_Grotesque({ subsets: ['latin'], variable: '--display' });
const body = Figtree({ subsets: ['latin'], variable: '--body' });
const mono = JetBrains_Mono({ subsets: ['latin'], variable: '--mono' });

export const metadata = {
  title: 'T3 Code, but native (unofficial)',
  description: 'A small native Windows app for Claude Code, Codex, OpenCode and Antigravity. An unofficial project, not affiliated with T3 Tools.',
};

export default function Layout({ children }) {
  return (
    <html lang="en" className={`${display.variable} ${body.variable} ${mono.variable}`}>
      <body>
        <Sky />
        <header className="bar">
          <Link href="/" className="name">T3 Code <em>Native</em></Link>
          <span className="right">
            <span className="unofficial">Unofficial · not affiliated with T3 Tools</span>
            <a className="repo" href="https://github.com/itarqos5/T3Code-Native">GitHub</a>
          </span>
        </header>
        {children}
        <footer>
          <p>
            A personal project. It is not made, endorsed or maintained by T3 Tools, Inc., the makers
            of <a href="https://github.com/pingdotgg/t3code" rel="noreferrer">T3 Code</a>, whose
            names are their trademarks. Networking by Tailscale, also not affiliated.
            Source: <a href="https://github.com/itarqos5/T3Code-Native">github.com/itarqos5/T3Code-Native</a>.
          </p>
        </footer>
      </body>
    </html>
  );
}
