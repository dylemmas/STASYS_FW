# Factory keys

**Last updated:** 2026-12-26

This directory holds the manufacturer secret keys. **The `.pem`/`.key` files in
this directory are gitignored and must never be committed or uploaded anywhere.**

## Keys

| File | Purpose |
|------|---------|
| `mfr_signing_key.pem` | Manufacturer attestation key — signs per-device certificates |
| `secure_boot_signing_key.pem` | Secure Boot V2 image signing key (separate key, separate risk) |

## Generation (once, on the developer PC)

```bash
# Manufacturer attestation key (ECDSA P-256)
openssl ecparam -name prime256v1 -genkey -noout -out factory/mfr_signing_key.pem

# Secure Boot V2 signing key (use espsecure so the digest format is correct)
python ~/.platformio/packages/tool-esptoolpy/espsecure.py generate_signing_key \
  --version 2 factory/secure_boot_signing_key.pem
```

## Backup requirements

- **Losing `secure_boot_signing_key.pem` bricks every board whose secure-boot
  eFuse has been burned** — the chip will refuse to boot any image you can sign.
- Losing `mfr_signing_key.pem` means existing devices still verify (the app
  holds only the public key), but you can no longer provision new devices.
- Keep offline copies (password manager / printed QR / sealed envelope).
  Both keys should be passphrase-protected at rest.

## Public outputs

```bash
python Firmware_STASYS32/tools/provision.py --export-root
# writes the attestation root public key to
# ssa_app/assets/auth/mfr_root_pubkey.bin  (this file IS committed)
```
