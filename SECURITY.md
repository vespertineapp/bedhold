# Reporting a security issue

Use the repository’s **Security → Advisories → Report a vulnerability**
button to [open a private report](https://github.com/vespertineapp/bedhold/security/advisories/new).
If private reporting is unavailable, keep the details private. Please keep
vulnerability reports out of public issues and pull requests.

Include the revision, operating system, compiler and flags, the affected
entry point, and the smallest synthetic input or call sequence that shows
the problem. Describe the impact and what you expected. A sanitized
diagnostic from a debugger or sanitizer helps. Omit personal paths, keys,
recordings and data from other users.

The C library, Swift wrapper, examples and build scripts are in scope.
For a problem in a player or decoder, tell us which boundary the input
crossed and whether you could reproduce it with just this library.
