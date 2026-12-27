#!/bin/bash
# Script to remove obsolete markdown documentation files
# These are historical status updates and implementation notes that are no longer needed

cd "$(dirname "$0")"

echo "Removing obsolete markdown files..."

# Status/Historical files (already completed work)
rm -fv ADVANCED-FEATURES-PLAN.md
rm -fv AGENT-OPTIMIZATIONS.md
rm -fv CODEX-ARCHITECTURE-ANALYSIS.md
rm -fv COMPLETE-IMPLEMENTATION-SUMMARY.md
rm -fv ENHANCEMENTS-COMPLETE.md
rm -fv FINAL-IMPLEMENTATION-SUMMARY.md
rm -fv FINAL-STATUS.md
rm -fv FIX-NOTES.md
rm -fv MODEL-FAMILIES.md
rm -fv MULTILINE-FIX.md
rm -fv PARALLEL-SUBAGENTS.md
rm -fv PASTE-SUPPORT.md
rm -fv PHASE4-HANDOFF.md
rm -fv TUI-AGENT-PHASE2.md
rm -fv TUI-UPGRADE.md
rm -fv SSH-COMPOSER.md

echo "Done. Keeping these useful docs:"
ls -1 *.md | grep -v "^tests/"

echo ""
echo "Kept files are:"
echo "- README.md (project overview)"
echo "- CLAUDE-CODE-PARITY.md (architecture reference)"
echo "- REMAINING-IMPROVEMENTS.md (future work)"
echo "- CLAUDE.md (AI instructions)"
echo "- MCP.md (MCP documentation)"
echo "- OAUTH.md (OAuth documentation)"
echo "- PORTABILITY.md (platform notes)"
echo "- PROVIDERS.md (provider configuration)"
echo "- SECURITY.md (security notes)"
echo "- SUBAGENTS.md (subagent documentation)"
echo "- COWORK-COMPARISON.md (feature comparison)"
echo "- CACHING.md (caching documentation)"
