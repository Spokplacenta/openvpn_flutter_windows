# Risque n°1 : ce que l'Interactive Service d'OpenVPN 2.7 accepte d'un utilisateur standard

*Analyse des sources, 2026-10-26. Elle sera confirmée sur VM avec `Test-InteractiveService.ps1` (voir `README.md`).*

Sources lues :

| Dépôt | Branche | Commit |
|---|---|---|
| `OpenVPN/openvpn` | `release/2.7` | `cddfc8cb` (2026-10-22) |
| `OpenVPN/openvpn-build` (MSI) | `master` | `20b903e6` |
| `OpenVPN/openvpn-gui` | `master` | `91c7fc05` |

Les chemins `interactive.c`, `validate.c`, `validate.h` et `common.c` sont sous `src/openvpnserv/`. Le chemin `msi.wxs` est sous `windows-msi/`, et `access.c` est dans openvpn-gui.

---

## 0. En bref

- **Pour un utilisateur standard**, le service n'admet qu'**un seul emplacement** de configuration : le `config_dir` global, lu dans `HKLM\SOFTWARE\OpenVPN` (par défaut `C:\Program Files\OpenVPN\config\`) et ses sous-dossiers.
  - Le dossier propre à l'app est **refusé**.
  - `%USERPROFILE%\OpenVPN\config` est **refusé**.
  - `--config stdin` est **refusé**.
- **`--management`, `--management-hold`, `--management-query-passwords`, `--log` et `--verb` sont permises** à tous, ainsi que les autres options de la liste blanche. L'argument fichier de mot de passe de `--management` n'est pas contrôlé.
- **Le contenu de la config n'est jamais contrôlé**, seul son emplacement l'est. Les options de la ligne de commande sont limitées à la liste blanche.
- Un membre du groupe **« OpenVPN Administrators »** ou du groupe **Administrators** échappe à tout contrôle. Pour Administrators, cela vaut **même sans élévation UAC**.
  - Les autres options et emplacements deviennent alors admis, et `stdin` aussi.
  - Le MSI **ne crée pas** ce groupe. OpenVPN GUI le crée à la demande, avec une élévation.
- **Conséquence pour le paquet** : en utilisateur standard, une config **dynamique** fournie par l'app exige que l'installeur de l'app fasse l'une de ces deux choses :
  - (a) mettre l'utilisateur dans « OpenVPN Administrators », en créant le groupe ;
  - (b) créer sous `config_dir` un dossier où l'utilisateur peut écrire.
  - Sinon, la connexion n'est possible que pour un administrateur, même non élevé.

---

## 1. Emplacements de configuration admis

### Ce que fait le service

1. `RunOpenvpn` (`interactive.c:3414`) se met dans la peau du client du tube (`ImpersonateNamedPipeClient`, `interactive.c:3492`). Il refuse le démarrage seulement si les deux conditions suivantes sont réunies (`interactive.c:3524-3536`) :
   - `ValidateOptions(...)` échoue ;
   - **et** `IsAuthorizedUser(...)` échoue.
2. `ValidateOptions` (`interactive.c:363`) découpe les options avec `CommandLineToArgvW`.
   - Un argument unique est traité comme `--config <arg>` (`interactive.c:398`).
   - Sinon, chaque argument qui commence par `--` passe par `CheckOption`.
3. `CheckOption` (`validate.c:327`) appelle `CheckConfigPath` (`validate.c:60-93`) quand l'option est `--config <arg>`. `CheckConfigPath` refuse dans ces cas :
   - si `config_dir` ne se termine pas par `\` ;
   - **si `fname` vaut `stdin`** (`validate.c:72-76`) : config par l'entrée standard **interdite** au non-autorisé ;
   - si le répertoire de travail ou le chemin contient `/` ;
   - si le chemin canonique (`PathCchCombine` avec le répertoire de travail, ou `PathCchCanonicalize`) **ne commence pas par `config_dir`**. La comparaison ignore la casse (`wcsnicmp`). Les `..` sont résolus avant la comparaison.
4. `config_dir` est lu par `GetOpenvpnSettings` (`common.c:111-116`) :
   - valeur `HKLM\SOFTWARE\OpenVPN\config_dir`, sinon `<install>\config\` ;
   - un `\` final est ajouté.
   - C'est **le seul** dossier connu du contrôle : il n'existe pas de dossier propre à l'utilisateur côté service.
5. Le MSI écrit `config_dir = [CONFIGDIR]` (`msi.wxs:841-848`), et `CONFIGDIR` vaut `<PRODUCTDIR>\config` (`msi.wxs:480`).
   - Aucune `PermissionEx` n'est posée sur ce dossier, contrairement à `LOGDIR` (`msi.wxs:674`).
   - Il hérite donc des droits de `Program Files` : **lecture seule pour Users**, à confirmer par `icacls` sur la VM.

### Tableau des cas, pour un utilisateur standard

| Emplacement | Contrôle du service | Écriture par l'app |
|---|---|---|
| Dossier de l'app (`%LOCALAPPDATA%\…`) | **refusé** (`CheckConfigPath`) | oui |
| `%USERPROFILE%\OpenVPN\config` (dossier « utilisateur » d'OpenVPN GUI) | **refusé** : OpenVPN GUI pose la même question (`access.c:171`, `AuthorizeConfig` `access.c:214`) et propose d'ajouter l'utilisateur au groupe | oui |
| `config_dir` global | **admis** | **non** (droits de Program Files) |
| Sous-dossier de `config_dir` créé par l'installeur, accessible en écriture | **admis** (préfixe) | oui, si l'installeur l'a ouvert |
| `--config stdin` | **refusé** | — |
| Sans `--config` | admis si toutes les options sont dans la liste blanche, mais alors sans `--remote`… donc inutile | — |

---

## 2. Options permises

La liste blanche est définie dans `validate.c:30-50` et comparée **sans les deux tirets**, sensible à la casse :

```
auth-retry, config, log, log-append, management, management-forget-disconnect,
management-hold, management-query-passwords, management-query-proxy,
management-signal, management-up-down, mute, setenv, service, verb,
pull-filter, script-security
```

- Seul le premier élément (`--xxx`) est contrôlé. Les arguments qui ne commencent pas par `--` sont ignorés (`interactive.c:410-415`). Ainsi :
  - `--management 127.0.0.1 <port> <fichier-mdp>` est **permise**, et le fichier de mot de passe peut être n'importe où ;
  - `--log <chemin>` est **permise** à n'importe quel chemin. OpenVPN tourne sous le compte de l'utilisateur, donc ses droits s'appliquent.
- Exception : `--setenv opt …` est refusé (`validate.c:343-347`).
- **Hors liste**, donc refusées au non-autorisé :
  - `--askpass`, `--auth-user-pass <fichier>`, `--dev`, `--remote`, `--route`, `--up`, `--plugin`, `--management-client`, `--management-external-key`, `--writepid`, `--status`…
  - Elles restent possibles **dans le fichier de config**, qui n'est pas analysé par le service.
- **Pour le paquet**, la ligne de commande prévue est entièrement dans la liste blanche :
  - `--config`, `--management 127.0.0.1 <port> <pw>`, `--management-hold`, `--management-query-passwords`, `--log`, `--verb` ;
  - éventuellement `--service <event>` pour l'arrêt, `--pull-filter`, `--auth-retry`.
  - Les identifiants et la phrase de passe de la clé passent par l'interface de gestion (`username`/`password`), sans fichier.
  - `--status` et `bytecount` : utiliser `bytecount` par l'interface de gestion, pas `--status`.

### Autres contraintes utiles à l'étape 2

- **Taille** : le message de démarrage est limité à **4 096 WCHAR** au total (`interactive.c:457`). Une config passée par stdin serait donc tronquée de toute façon au-delà d'environ 8 Ko.
- **Réponse** (`interactive.c:305-345`) : trois lignes UTF-16.
  - Succès : `0x00000000` / `0x<pid>` / `Process ID`.
  - Erreur : `0x<code>` / **le message de validation ou le contexte** / le texte système.
  - Le message utile du refus est donc en **ligne 2**. Le client Rust du fork lit la ligne 3 et perd ce message (`service_ipc.rs`, `parse_service_response`).
  - Codes : `0x20000001` = `ERROR_STARTUP_DATA` (refus de validation), `0x20000000` = `ERROR_OPENVPN_STARTUP`.
- **Second message** : après le PID, si `openvpn.exe` se termine avec un code non nul, le service écrit sur le même tube `0x20000000 / OpenVPN exited with error: exit code = N` (`interactive.c:3740-3746`). Le tube doit donc rester lu.
- **Fermer le tube client n'arrête pas `openvpn.exe`**, d'après la boucle `interactive.c:3714-3730`, qui n'attend que le tube `--msg-channel` et l'événement d'arrêt du service. C'est contraire au commentaire du fork (« dropping it *is* the disconnect »). Le script le vérifie.
  - Arrêt propre : `signal SIGTERM` par l'interface de gestion, ou `--service <event>`.
  - Arrêt forcé : l'utilisateur a `PROCESS_TERMINATE` sur le processus (`interactive.c:3546`).
- **Processus** : `openvpn.exe` est lancé **sous le jeton de l'utilisateur** (`CreateProcessAsUserW`, `interactive.c:3683`), avec son environnement (`interactive.c:3668`), stdout vers `NUL`, et le répertoire de travail fourni. Les opérations privilégiées (routes, DNS, adaptateur) passent par `--msg-channel`.

---

## 3. Rôle du groupe « OpenVPN Administrators »

- `IsAuthorizedUser` (`validate.c:148-204`) autorise sans aucun contrôle d'option ni d'emplacement :
  1. le compte de service virtuel `NT SERVICE\OpenVPNService` ;
  2. un membre du groupe **Administrators** intégré, quel que soit son nom localisé (`GetBuiltinAdminGroupName`) ;
  3. un membre du groupe nommé dans `HKLM\SOFTWARE\OpenVPN\ovpn_admin_group`, par défaut **« OpenVPN Administrators »** (`validate.h:28-33`, `common.c:151-156`).
- **Appartenance** (`IsUserInGroup`, `validate.c:267-319`), selon deux contrôles :
  - présence du SID du groupe dans les groupes du jeton. `GetTokenGroups` ne filtre pas les attributs : un **administrateur non élevé** (SID Administrators en *deny-only* sous UAC) est donc **autorisé** ;
  - **ou** appartenance directe par `NetLocalGroupGetMembers`. Un ajout au groupe vaut donc **sans fermer la session**.
  - Si le groupe n'existe pas, `LookupAccountName` échoue sans erreur fatale : personne n'est autorisé par ce biais.
- **Le MSI ne crée pas le groupe.** Il ne fait que mémoriser son nom (`ADMINGROUP`, `msi.wxs:368-377` et `897-903`).
  - C'est OpenVPN GUI qui le crée **à la demande**, quand une config hors `config_dir` est refusée. Il lance alors, avec élévation, `net localgroup "<groupe>" /add & net localgroup "<groupe>" <user> /add` (`access.c:93-140`).
  - Sur une machine neuve, il n'existe donc **pas** tant que GUI ne l'a pas proposé.
- **Portée de sécurité** : un membre peut lancer **n'importe quelle** option ou config par le service, qui tourne en SYSTEM. Ce sont les opérations réseau privilégiées qui passent par le service ; `openvpn.exe` lui-même reste sous le compte de l'utilisateur. C'est un privilège réseau notable, pas un accès administrateur complet.

---

## 4. Pistes pour le paquet, à trancher après la VM

| Piste | Mise en œuvre par l'installeur (élevé) | Portée | Avis |
|---|---|---|---|
| **A. Groupe** | créer « OpenVPN Administrators » s'il manque, y ajouter l'utilisateur qui installe (ou `INTERACTIVE`, à tester : effet seulement après une nouvelle session) | utilisateurs choisis | **recommandée**. Elle reproduit ce que fait OpenVPN GUI. La config reste dans le dossier de l'app. |
| B. Sous-dossier de `config_dir` | `config_dir\<App>\` avec un droit de modification pour l'utilisateur | tous ceux qui peuvent y écrire, puisque le contenu des configs n'est pas contrôlé | acceptable si l'ACL est limitée à l'utilisateur ; sinon équivaut à donner A à tous |
| C. Rien | — | administrateurs seulement, même non élevés | à documenter comme limite |

- Dans tous les cas, le paquet peut détecter la situation avant `connect`, grâce aux `diagnostics()` : `config_dir`, `ovpn_admin_group`, `user_authorized`.
- Il doit traduire le refus `0x20000001` en `PlatformException` avec un code clair, par exemple `openvpn_not_authorized`, en reprenant le message de la ligne 2.

---

## 5. Ce que la VM doit confirmer

1. Les droits réels de `config_dir` après installation du MSI 2.7 (`icacls`).
2. Les refus prévus : dossier de l'app, `%USERPROFILE%\OpenVPN\config`, stdin, option hors liste ; et le message de la ligne 2.
3. Les cas admis : `config_dir` et son sous-dossier, avec `--management` et un fichier de mot de passe hors `config_dir`.
4. L'effet immédiat de l'ajout au groupe, sans nouvelle session.
5. Le comportement à la fermeture du tube client.
6. Le second message `0x20000000` quand `openvpn.exe` échoue.
