# Changelog

All notable changes are documented here. Commits use Conventional Commits and
versions follow Semantic Versioning.

## [Unreleased]

### Added
- Project specification, repository bootstrap, security/licensing docs.
- Local system-discovery script and sanitized `reports/system_inventory.json`.
- Public-source research notes for Voxy #656, Voxy #333, IGCIT #1350 and LWJGL.
- Native WGL `glClearNamedFramebufferfv` diagnostic probe.
- Repro evidence on Intel Arc B580, driver 32.0.101.8991: silent no-op for
  DSA-created immutable depth targets when the target FBO is not bound.

### Security
- Sanitized `reports/system_inventory.json` (removed local tool paths, local
  username and device instance ID), hardened `scripts/discover_system.ps1` to
  strip nested path/local identifiers, corrected stale private-repository
  statements, and added `reports/public-exposure-audit.md` documenting
  historical exposure without rewriting git history.
