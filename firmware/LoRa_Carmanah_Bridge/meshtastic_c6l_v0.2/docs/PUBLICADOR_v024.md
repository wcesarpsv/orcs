# Publicador C6L v0.2.4: envio sem barreira de sincronizacao

O publicador anterior exigia `clock.synchronize()` antes de cada snapshot. Uma resposta de hora perdida bloqueava novas tentativas de enviar jackpots mesmo quando o C6L ja estava sincronizado. A v0.2.4 busca dados novos e tenta enviar a cada quatro minutos sem essa espera.

A sincronizacao funciona em uma thread separada. Um pedido inicial nao bloqueante e repetido com intervalo minimo de 180 segundos enquanto nao houver confirmacao; ao confirmar, o polling de hora para. Pedidos de hora do C6L sao respondidos mesmo depois disso. Um erro correlacionado CLOCK_UNSET/CLOCK_BEHIND solicita ajuda em segundo plano. A confirmacao de hora pode antecipar a proxima busca/envio.

Nenhuma alteracao no firmware do C6L e necessaria. A validacao inicial de hora, GEN/EXP, autenticacao, chave vinculada e sequencia persistida permanecem no receptor. API bloqueada nao produz envio de valores. A retencao de seis horas do firmware v0.2.3 e preservada.

Para instalar no Windows, veja `LEIA_PRIMEIRO.txt`: encerre o publicador anterior e execute `iniciar_loop.cmd` deste pacote, com TH01 em `192.168.2.81`. Nao execute programas duplicados. `testar_painel.cmd` continua disponivel para um envio unico; use o modo loop para manter o servico de hora ativo.

A ausencia do ACK de entrega nao anula uma resposta JP1ACK autenticada e correspondente ao snapshot; o publicador continua aguardando o relatorio da ponte. Sem relatorio, a entrega permanece nao confirmada e o ciclo seguinte pode tentar novamente. O pacote nao garante cobertura nem elimina perdas da malha.

## Validacao

```bash
python3 -m pip install -r requirements.txt pytest
python3 -m pytest -q tests
```

30 testes aprovados: respostas/erros correlacionados; autenticacao; fluxo repetido sem ACK de hora; confirmacao da ponte com/sem ACK de entrega; erro CLOCK_UNSET tratado sem bloquear; polling limitado e encerrado apos confirmar; proximo ciclo apos entrega falha; API bloqueada; servico de hora ativo enquanto aguarda. Testes com radios fisicos permanecem pendentes.

O `jackpot_mesh.py` neste ZIP e uma copia do transporte compartilhado do repositorio em `../meshtastic_v0.1/`, sem alteracoes. Os scripts da v0.2.4 tambem funcionam na arvore original do repositorio usando esse transporte compartilhado.
