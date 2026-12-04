#!/usr/bin/env bash
# Connectivity health-check for the port-docs Obsidian vault MCP server.
#
# The MCP server is a stdio process launched over SSH to a remote host
# (see ~/.claude.json -> mcpServers.port-docs). If that host is unreachable
# or the vault script is missing, Claude Code silently has no vault tools —
# no error, no warning. This script makes that failure visible on demand.
#
# Usage: tools/check-vault.sh

set -uo pipefail

VAULT_HOST="coleshores@192.168.4.246"
VAULT_SCRIPT="/home/coleshores/local-ai/port-docs-mcp/scripts/start-mcpvault.sh"
TIMEOUT=6

echo "checking port-docs vault connectivity..."
echo "  host:   $VAULT_HOST"
echo "  script: $VAULT_SCRIPT"
echo

if ! ssh -o BatchMode=yes -o ConnectTimeout="$TIMEOUT" -o StrictHostKeyChecking=accept-new \
     -o GSSAPIAuthentication=no -o PreferredAuthentications=publickey \
     "$VAULT_HOST" 'test -x '"$VAULT_SCRIPT"'' 2>/tmp/check-vault-ssh-err.$$; then
  echo "FAIL: cannot reach $VAULT_HOST or start-mcpvault.sh is missing/not executable."
  echo "  ssh error (if any):"
  sed 's/^/    /' /tmp/check-vault-ssh-err.$$ 2>/dev/null
  rm -f /tmp/check-vault-ssh-err.$$
  echo
  echo "Effect: the port-docs MCP tools will silently be unavailable in Claude Code"
  echo "sessions until this host/script is reachable again."
  exit 1
fi
rm -f /tmp/check-vault-ssh-err.$$

echo "OK: host reachable and start-mcpvault.sh is executable."
exit 0
