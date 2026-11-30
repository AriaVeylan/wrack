# Security

The current development version is the supported target for fixes; there is no
long-term support branch.

For memory-safety bugs, arbitrary file writes, or similar vulnerabilities, use
this repository's **Security → Report a vulnerability** option when available.
If private reporting is unavailable, open an issue requesting a private contact
without posting exploit details or sensitive files. No response deadline is
promised. Include the version, build flags, a minimal synthetic reproducer, and
sanitizer output. Do not attach private artwork or credentials.

Recipes are bounded data instructions: they cannot run a shell, include files,
unlock headers, or resize documents. Named outputs are published atomically;
the engine commits only after the whole recipe succeeds. These guarantees do
not ensure that a deliberately glitched file remains valid for its viewer.
