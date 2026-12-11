file(READ "${recipe}" metadata)
file(SHA256 "${payload}" digest)
file(WRITE "${payload}.manifest" "${metadata}sha256=${digest}\n")
