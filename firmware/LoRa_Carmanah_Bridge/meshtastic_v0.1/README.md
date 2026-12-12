# Jackpots pelo Meshtastic — teste v0.1

O notebook consulta a API do ORCS, conecta ao Heltec TH01 pelo Wi-Fi ou USB e envia os três jackpots como mensagem direta ao C6L TM01. Os aparelhos usam o Meshtastic já instalado. O C6L mostra a mensagem e ela também pode ser lida no aplicativo conectado ao TM01.

Esta versão valida o transporte até o C6L. A saída IEEE 802.15.4 para o painel Carmanah ainda não foi implementada neste firmware Meshtastic. A versão funcional anterior do rádio direto permanece em `../releases/v0.2`.

## Aparelhos deste teste

| Aparelho | Nome | Node ID |
|---|---|---|
| Heltec V4 | Toronto Home 01 / TH01 | `!92560428` |
| M5Stack Unit C6L | Toronto Mobile 01 / TM01 | `!f115b064` |

Ambos permanecem em US / LongFast, slot 20. O programa não altera a configuração dos rádios. Ele solicita ACK e usa Hop Limit 3. A chave pública do TM01 precisa estar no banco do TH01 para enviar mensagens diretas. Os nós da malha podem retransmitir os pacotes conforme suas configurações e alcance. A entrega por repetidores precisa de teste de campo.

## Primeiro envio no Windows

Baixe `jackpot_mesh.py`, `requirements.txt` e `enviar_jackpots.cmd` para a mesma pasta. Com Python instalado, abra `enviar_jackpots.cmd` e pressione Enter para usar o IP atual do TH01, `192.168.2.81`, ou informe outro IP se ele mudar. O iniciador cria um ambiente Python local e instala a dependência fixada em `requirements.txt`.

Antes de executar, desconecte o aplicativo do TH01 para liberar a conexão TCP. Mantenha o Heltec ligado no Wi-Fi de casa. Você pode manter o aplicativo conectado ao TM01 por Bluetooth para observar a chegada.

O iniciador envia apenas um pacote com valores atuais da API e aguarda até 90 segundos pela confirmação do TM01. O pacote também fica visível como mensagem no C6L. Se a chave pública estiver ausente, troque uma mensagem direta entre os aparelhos pelo aplicativo antes de repetir o teste. Evite repetir envios seguidos enquanto aguarda uma confirmação.

Para preparar e rodar manualmente no PowerShell, dentro da pasta dos arquivos, execute cada linha separadamente.

```powershell
py -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
$jackpotHost = Read-Host 'IP do Heltec TH01'
.\.venv\Scripts\python.exe jackpot_mesh.py --host $jackpotHost --once
```

Para deixar o envio automático ativo, retire `--once`.

```powershell
.\.venv\Scripts\python.exe jackpot_mesh.py --host $jackpotHost
```

O processo precisa permanecer aberto e o notebook ligado. Ctrl+C encerra o programa. A API é consultada a cada dois minutos. Alterações são enviadas na consulta seguinte e os valores são reenviados a cada quatro minutos como atualização periódica. Falhas de rede e dados vencidos não provocam o reenvio de valores antigos. O relógio do notebook deve estar correto.

Se preferir conectar ao Heltec pelo USB, use sua porta atual.

```powershell
.\.venv\Scripts\python.exe jackpot_mesh.py --port COM34 --once
```

## Confirmar a chegada

`QUEUED` informa apenas que a biblioteca entregou o pacote ao rádio local. `ACK FROM TM01` informa que a confirmação veio do C6L. A ausência de ACK pode ocorrer mesmo com entrega, caso a confirmação não volte. Confira o display ou o aplicativo. Uma confirmação de rádio não confirma atualização do painel.

Para conferir os campos de um pacote recebido por USB no C6L, feche o instalador e o monitor serial e use a porta atual do C6L.

```powershell
.\.venv\Scripts\python.exe jackpot_mesh.py --port COM36 --listen
```

O monitor aceita apenas mensagens dirigidas ao TM01 e originadas do TH01, valida os valores e a validade temporal, e ignora sequências antigas durante a sessão. Essa filtragem diagnóstica não substitui autenticação adicional na futura integração com o painel. O monitor não transmite para o Carmanah.

## Formato do pacote

```text
JP1;RJone=70;RJtwo=20;RJthree=10;GEN=1797096707;EXP=1797097007;SEQ=1797096707000000000
```

Este é apenas um exemplo de formato. O programa consulta valores atuais antes de transmitir. `GEN` e `EXP` são os horários Unix fornecidos pela API. `SEQ` é uma sequência baseada no horário do notebook em nanossegundos. `RJone` recebe Lotto Max, `RJtwo` recebe Gold Ball e `RJthree` recebe Maxmillions, seguindo a versão anterior.

## Verificação realizada

Foram executados 19 testes automatizados de validação, formato, identificação do rádio e confirmação de entrega. A API real foi consultada com validação TLS. As assinaturas da biblioteca Meshtastic 2.7.11 foram conferidas. A transmissão real aos aparelhos do usuário ainda depende da execução no notebook local, sem acesso aos dispositivos a partir deste ambiente.

```powershell
.\.venv\Scripts\python.exe jackpot_mesh.py --check-api
```

Esse comando consulta a API sem conectar ao rádio nem transmitir por RF.

## Próxima integração com o painel

A ponte do C6L precisará receber e validar os pacotes Meshtastic e gerar os quadros Carmanah no canal IEEE 802.15.4 12 e PAN `0x3332`. A coexistência com Bluetooth/Wi-Fi no ESP32-C6 e os callbacks de rádio precisam de compilação e validação física. Um teste de transporte aprovado não equivale a uma ponte de painel concluída.

Referências oficiais

- https://python.meshtastic.org/
- https://meshtastic.org/docs/software/python/cli/usage/
