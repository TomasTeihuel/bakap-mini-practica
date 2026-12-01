#!/usr/bin/env python3
"""Decrypt a BAKAP Mini payload using its envelope metadata."""

import argparse
import base64
import binascii
import getpass
from pathlib import Path

from cryptography.hazmat.primitives.ciphers.aead import AESGCM


def read_env_value(path: Path, key: str) -> str:
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        name, value = line.split("=", 1)
        if name.strip() == key:
            return value.strip().strip('"').strip("'")
    raise ValueError(f"No se encontro {key} en {path}")


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Descifra un respaldo BAKAP Mini sin modificar el original."
    )
    parser.add_argument("encrypted_file", type=Path)
    parser.add_argument("output_zst", type=Path)
    parser.add_argument(
        "--ask-dek",
        action="store_true",
        help="solicita de forma oculta la DEK base64 mostrada en la web",
    )
    parser.add_argument("--metadata-tsv", type=Path)
    parser.add_argument("--kek-env", type=Path)
    args = parser.parse_args()

    if args.ask_dek:
        entered_dek = "".join(getpass.getpass("DEK base64 (no se mostrara): ").split())
        try:
            dek = base64.b64decode(entered_dek, validate=True)
        except binascii.Error as error:
            raise ValueError(
                "DEK invalida: copia solamente el primer valor de la seccion "
                "'Clave de descifrado' usando su boton de copiar"
            ) from error
    elif args.metadata_tsv and args.kek_env:
        fields = args.metadata_tsv.read_text(encoding="utf-8").strip().split("\t")
        if len(fields) != 3:
            raise ValueError("Metadatos invalidos: se esperaban DEK, IV y auth tag")
        encrypted_dek, envelope_iv, envelope_tag = map(base64.b64decode, fields)
        kek = base64.b64decode(read_env_value(args.kek_env, "BACKUP_MASTER_KEK"))
        if len(kek) != 32:
            raise ValueError("La clave maestra debe contener 32 bytes")
        dek = AESGCM(kek).decrypt(envelope_iv, encrypted_dek + envelope_tag, None)
    else:
        parser.error("usa --ask-dek o entrega --metadata-tsv y --kek-env")
    if len(dek) != 32:
        raise ValueError("La DEK debe contener 32 bytes")

    payload = args.encrypted_file.read_bytes()
    if len(payload) < 4:
        raise ValueError("Archivo cifrado incompleto")
    nonce_length = int.from_bytes(payload[:4], "big")
    if nonce_length != 12 or len(payload) <= 4 + nonce_length + 16:
        raise ValueError("Encabezado BAKAP invalido")
    nonce = payload[4:4 + nonce_length]
    plaintext = AESGCM(dek).decrypt(nonce, payload[4 + nonce_length:], None)

    args.output_zst.parent.mkdir(parents=True, exist_ok=True)
    args.output_zst.write_bytes(plaintext)
    args.output_zst.chmod(0o600)


if __name__ == "__main__":
    main()
