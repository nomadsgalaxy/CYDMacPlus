#!/bin/sh
# Rewrites the PEM list in lib/tinymac_update/src/tmu_roots.h from the system
# trust store. Run it when GitHub changes CAs, and check what's connected:
#   openssl s_client -connect release-assets.githubusercontent.com:443 -showcerts </dev/null
set -eu
out=$(dirname "$0")/../../lib/tinymac_update/src/tmu_roots.h
head -n 7 "$out" > "$out.new"
for n in USERTrust_ECC_Certification_Authority USERTrust_RSA_Certification_Authority \
         Sectigo_Public_Server_Authentication_Root_E46 Sectigo_Public_Server_Authentication_Root_R46 \
         ISRG_Root_X1 ISRG_Root_X2 DigiCert_Global_Root_G2; do
    echo "    // $n" >> "$out.new"
    sed 's/.*/    "&\\n"/' "/etc/ssl/certs/$n.pem" >> "$out.new"
done
echo '    ;' >> "$out.new"
mv "$out.new" "$out"
