# Atualização assinada (Wi-Fi)

Com `sensor-porta/assinatura.pub` no repositório, o firmware lean só aplica por Wi-Fi um `.rbl`
assinado com a chave privada correspondente. O sensor guarda só a chave pública.
Sem esse arquivo, o firmware sai como antes (aceita qualquer `.rbl`) e o build avisa.

## Como o sensor confere
O cabeçalho RBL (96 bytes) fica na RAM enquanto o resto vai para a área de OTA. Depois de tudo
recebido, o sensor lê a flash de volta, confere a assinatura e só então grava o cabeçalho.
Sem o cabeçalho o bootloader não faz nada: queda de energia, queda de Wi-Fi ou arquivo recusado
deixam o firmware atual funcionando. Recusa: HTTP 403 com o motivo em `msg`.

## Chave (uma vez, no PC; a atual foi criada em 27/12, pública em `assinatura.pub`)
    python sensor-porta/tools/assinar.py criar-chave C:\Users\<você>\echofi-chave
Cria a chave privada com senha nessa pasta (fora do repositório) e a pública em
`sensor-porta/assinatura.pub` (essa vai para o repositório). Copie a privada para outro lugar.
- **Perdeu a chave ou a senha:** o sensor recusa toda atualização por Wi-Fi; só gravando pelos fios.
- **Chave vazou:** gere outra, compile com a pública nova, assine com a antiga e atualize.

## Assinar
    python sensor-porta/tools/assinar.py assinar <arquivo.rbl> --chave <echofi-firmware.key>
Vale para o `.rbl` baixado da CI e para o compilado no PC com a chave do ar (ou use
`ECHOFI_SIGN_KEY=<chave> ./build.sh lean`). A chave privada nunca vai para a CI.

## Primeira instalação (sem risco de precisar dos fios)
O firmware que está no sensor hoje não confere nada, então aceita qualquer um destes:
1. Gravar o de **ensaio** (`ECHOFI_ASSINATURA=ensaio ./build.sh lean`): confere, mas aplica mesmo se falhar.
2. Enviar um arquivo assinado e ler a resposta:
   `curl -X POST --data-binary @arquivo-assinado.rbl http://<sensor>/api/ota`
   Tem de vir `"assinatura":"ok"`.
3. Só então gravar o definitivo (sem a variável), também assinado, e depois `POST /api/reboot`.

## Nível de segurança
`ECHOFI_FW_LEVEL` (pins.env) vai dentro da assinatura. Subir o número impede voltar para arquivos
assinados antes. Fica em 1: voltar versão continua possível. Para voltar depois de subir, basta
assinar o `.rbl` antigo de novo com o nível atual.

## Teste no PC
    ./build.sh lean && python3 host/test_fw.py out/bk7238-lean/OpenBK7238_lean.rbl
