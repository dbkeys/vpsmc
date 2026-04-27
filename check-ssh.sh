#!/bin/bash
#
# check-ssh.sh - A utility to verify SSH connectivity for servers in a JSON file.
#
# This script reads `servers.json` for connection aliases (nicks), gets host/port
# from SSH config, matches server fingerprints, and reports whether SSH
# connections succeed, fail, or are key-matched but unverified.
# It will automatically add trusted keys to known_hosts on first contact and
# supports connecting through a jump host specified in the JSON file.
#

# --- Configuration ---
JSON_FILE="servers.json"
SSH_TIMEOUT=5

# --- Colors ---
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

# --- Prerequisites ---
for cmd in jq ssh ssh-keyscan ssh-keygen; do
    if ! command -v "$cmd" &>/dev/null; then
        echo -e "${RED}Missing required command: $cmd${NC}"
        exit 1
    fi
done

# --- Validate JSON ---
if [[ ! -f "$JSON_FILE" ]]; then
    echo -e "${RED}Error: '$JSON_FILE' not found.${NC}"
    exit 1
fi

# --- Main ---
echo
echo -e "${YELLOW}Starting SSH connectivity check for servers in '$JSON_FILE'...${NC}"
echo "--------------------------------------------------------"

# Extract nicks
NICKS=$(jq -r '.vpsmc.machines[].nick' "$JSON_FILE")

for NICK in $NICKS; do
    printf "Checking host: %-20s ... " "$NICK"

    # Get host and port from ssh config
    HOST=$(ssh -G "$NICK" 2>/dev/null | awk '/^hostname / {print $2}')
    PORT=$(ssh -G "$NICK" 2>/dev/null | awk '/^port / {print $2}')
    [[ -z "$HOST" || -z "$PORT" ]] && { echo -e "[ ${RED}FAILED (no ssh config)${NC} ]"; continue; }

    # Get expected fingerprints and jump_host from servers.json
    # The trailing '=' is removed to normalize the fingerprint for comparison.
    FP_ECDSA=$(jq -r --arg nick "$NICK" '.vpsmc.machines[] | select(.nick == $nick) | .public_keys[] | select(.type == "ECDSA") | ."SHA-256" // empty' "$JSON_FILE" | sed 's/=$//')
    FP_RSA=$(jq -r --arg nick "$NICK" '.vpsmc.machines[] | select(.nick == $nick) | .public_keys[] | select(.type == "RSA") | ."SHA-256" // empty' "$JSON_FILE" | sed 's/=$//')
    FP_ED25519=$(jq -r --arg nick "$NICK" '.vpsmc.machines[] | select(.nick == $nick) | .public_keys[] | select(.type == "ED25519") | ."SHA-256" // empty' "$JSON_FILE" | sed 's/=$//')
    JUMP_HOST=$(jq -r --arg nick "$NICK" '.vpsmc.machines[] | select(.nick == $nick) | .jump_host // empty' "$JSON_FILE")

    # Construct the ssh-keyscan command, using the jump host if specified
    KEYSCAN_CMD="ssh-keyscan -p \"$PORT\" -T \"$SSH_TIMEOUT\""
    if [[ -n "$JUMP_HOST" ]]; then
        KEYSCAN_CMD="$KEYSCAN_CMD -J \"$JUMP_HOST\""
    fi
    KEYSCAN_CMD="$KEYSCAN_CMD \"$HOST\""

    # Run ssh-keyscan to get fingerprints
    HOST_KEYS=$(eval "$KEYSCAN_CMD" 2>/dev/null)
    [[ -z "$HOST_KEYS" ]] && { echo -e "[ ${RED}FAILED (no keyscan)${NC} ]"; continue; }

    # Save to temp file and gather all received fingerprints
    TMP_KEYS=$(mktemp)
    echo "$HOST_KEYS" > "$TMP_KEYS"

    RECEIVED_FP_RSA=""
    RECEIVED_FP_ECDSA=""
    RECEIVED_FP_ED25519=""

    while read -r fp type; do
        case "$type" in
            rsa) RECEIVED_FP_RSA="$fp" ;;
            ecdsa) RECEIVED_FP_ECDSA="$fp" ;;
            ed25519) RECEIVED_FP_ED25519="$fp" ;;
        esac
    done < <(ssh-keygen -lf "$TMP_KEYS" | awk '{gsub(/^SHA256:/,"",$2); gsub(/=$/,"",$2); gsub(/[()]/, "", $4); print $2, tolower($4)}')
    
    rm -f "$TMP_KEYS"

    # Check for a match among the populated variables
    MATCHED=false
    if [[ -n "$FP_RSA" && "$FP_RSA" == "$RECEIVED_FP_RSA" ]]; then MATCHED=true; fi
    if [[ -n "$FP_ECDSA" && "$FP_ECDSA" == "$RECEIVED_FP_ECDSA" ]]; then MATCHED=true; fi
    if [[ -n "$FP_ED25519" && "$FP_ED25519" == "$RECEIVED_FP_ED25519" ]]; then MATCHED=true; fi

    if $MATCHED; then
        # Fingerprint is correct. Now ensure the key is in known_hosts.
        if ! ssh-keygen -F "$HOST" &>/dev/null && ! ssh-keygen -F "[$HOST]:$PORT" &>/dev/null; then
            # Host key is NOT known, so add it automatically.
            printf "(adding key...) "
            echo "$HOST_KEYS" >> ~/.ssh/known_hosts
        fi

        # Now that the key is guaranteed to be known, attempt login.
        # Use the NICK alias to ensure all ~/.ssh/config options are used (User, IdentityFile, etc.)
        if ssh -o ConnectTimeout="$SSH_TIMEOUT" -o BatchMode=yes -q "$NICK" exit &>/dev/null; then
            echo -e "[ ${GREEN}OK${NC} ]"
        else
            # Key is known, fingerprint matches, but login fails. This is likely an auth key issue.
            echo -e "[ ${RED}FAILED (auth)${NC} ]"
        fi
    else
        echo -e "[ ${RED}FAILED (fingerprint mismatch)${NC} ]"
        echo -e "    ${BLUE}DETAILS:${NC}"
        echo -e "      ECDSA   - Expected: SHA256:${FP_ECDSA:-<none>}"
        echo -e "              - Received: SHA256:${RECEIVED_FP_ECDSA:-<none>}"
        echo -e "      RSA     - Expected: SHA256:${FP_RSA:-<none>}"
        echo -e "              - Received: SHA256:${RECEIVED_FP_RSA:-<none>}"
        echo -e "      ED25519 - Expected: SHA256:${FP_ED25519:-<none>}"
        echo -e "              - Received: SHA256:${RECEIVED_FP_ED25519:-<none>}"
    fi
done

echo "--------------------------------------------------------"
echo -e "${YELLOW}Check complete.${NC}"

