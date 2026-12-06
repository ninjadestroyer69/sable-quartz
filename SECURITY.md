# Security policy

## Supported versions

Only the latest version (the newest release on the
[Releases](https://github.com/retromodding90/Open-rFactor/releases) page) is supported: a security fix comes as a new
version, and older versions are not patched.

## Reporting a vulnerability

Please do not report a security flaw in a public issue. Report it privately, with GitHub's private vulnerability
reporting: the repository's **Security** tab, then **Report a vulnerability**
(<https://github.com/retromodding90/Open-rFactor/security/advisories/new>).

Say in the report:

- the version (the launcher's page About, or the first line of `log.txt`);
- what an attacker can do, and what they need for it: a crafted mod or archive, a multiplayer server or client, a
  file shared online, access to the machine;
- the steps to reproduce it, and a proof of concept if you have one (never a file of the game).

The report stays private between you and the author until a fixed version is out; please keep the details private
until then. Both programs are in scope: `rfpc.exe` (this repository) and the launcher `Open-rFactor.exe`, whose sources
are not published.
