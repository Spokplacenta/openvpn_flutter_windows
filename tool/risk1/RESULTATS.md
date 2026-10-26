# Risque n°1 : résultats sur machine réelle

*2026-10-26, VM Parallels « Windows 11 » : Windows 11 Pro ARM64, build 26100. OpenVPN **2.7.8 I002 ARM64** officiel (MSI vérifié par SHA-256 et Authenticode « OpenVPN Inc. »), DCO 2.8.14.*

Les tests ont été lancés avec `Test-InteractiveService.ps1` par `prlctl exec --user risk1`.

- `risk1` est un compte local membre de `Utilisateurs` seulement. Son jeton contient `Utilisateurs`, `INTERACTIF` et le niveau d'intégrité moyen.
- `prlctl exec` ne charge pas le profil. Un lanceur fixe donc `USERPROFILE`, `LOCALAPPDATA` et `TEMP` sur `C:\Users\risk1`, créé au préalable.
- Les sorties complètes sont dans `C:\risk1\resultats\` sur la VM.

## Installation observée

- **`HKLM\SOFTWARE\OpenVPN`** :
  - `exe_path` = `C:\Program Files\OpenVPN\bin\openvpn.exe` ;
  - `config_dir` = `C:\Program Files\OpenVPN\config\` ;
  - `ovpn_admin_group` = `OpenVPN Administrators`.
- **Droits de `bin` et `config`** : `BUILTIN\Utilisateurs:(RX)`, hérités de Program Files. **Un utilisateur standard ne peut pas écrire dans `config_dir`.**
- **Groupe « OpenVPN Administrators »** : **absent** après installation, comme le prévoyaient les sources.
- **Service** `OpenVPNServiceInteractive` : LocalSystem, automatique, `C:\Program Files\OpenVPN\bin\openvpnserv.exe`.

## Cas

Les cas 1 à 6 sont joués en utilisateur standard, hors du groupe.

| # | Cas | Attendu (`ANALYSE.md`) | Obtenu | Code | Ligne 2 de la réponse |
|---|---|---|---|---|---|
| 1 | config dans `%LOCALAPPDATA%\OpenVpnFlutterWindowsRisk1` | refus | **refus** | `0x20000001` | You have specified a config file location (`…\risk1-test.ovpn` relative to `…`) that requires admin approval. This error may be avoided by adding your account to the "OpenVPN Administrators" group |
| 2 | `%USERPROFILE%\OpenVPN\config` | refus | **refus** | `0x20000001` | idem |
| 3 | `config_dir` global (fichier copié par un administrateur) | accepté | **accepté**, PID ; interface de gestion `>HOLD:` ; `state` = CONNECTING | `0x00000000` | `0x<pid>` / `Process ID` |
| 4 | sous-dossier de `config_dir` ouvert en modification à `Utilisateurs`, avec un fichier de mot de passe de gestion dans `%TEMP%` et `-ReleaseHold` | accepté | **accepté** : `ENTER PASSWORD:` → `SUCCESS: password is correct` ; `hold release` → `>PASSWORD:Need 'Auth'` → `>STATE:…,WAIT` ; journal : `Closing ovpn-dco interface` | `0x00000000` | `0x<pid>` / `Process ID` |
| 5 | `--config stdin` | refus | **refus** | `0x20000001` | You have specified a config file location (stdin relative to `…\Temp`) that requires admin approval… |
| 6 | option hors liste (`--dev tun`) | refus | **refus** | `0x20000001` | You have specified an option (--dev) that may be used only with admin approval… |
| 7 | groupe créé et `risk1` ajouté **pendant** la vie d'un processus `risk1` dont le jeton ne contient pas le groupe (vérifié par `whoami /groups`) ; refait 1, 2 et 5 | accepté sans nouvelle session | **accepté** pour 1, 2 et 5 | `0x00000000` | `0x<pid>` / `Process ID` |
| 8 | administrateur **non élevé** (Administrators en « refus uniquement », niveau moyen), config hors `config_dir` (`C:\risk1\admin-case`) | accepté | **accepté** ; interface de gestion OK | `0x00000000` | `0x<pid>` / `Process ID` |

Dans tous les refus, la ligne 3 vaut `(null)`. **Le seul message utile est la ligne 2.**

### Autres constats

- **Fermeture du tube** : dans les **7 lancements acceptés**, le script affiche « *openvpn.exe still runs: closing the pipe does NOT stop it* ». Fermer le tube client n'arrête pas `openvpn.exe`, conformément à l'analyse et contrairement au commentaire du client Rust du fork.
- **Arrêt par `signal SIGTERM`** sur l'interface de gestion :
  - il répond `SUCCESS: signal SIGTERM thrown`, et le processus s'arrête ;
  - le journal montre `SIGTERM[hard,] received, process exiting` puis `>STATE:…,EXITING,SIGTERM` ;
  - aucun second message du service, puisque le code de sortie vaut 0.
- **`--config stdin` ne fonctionne pas, même pour un utilisateur autorisé** (cas 7, stdin) :
  - le service accepte, mais `openvpn.exe` n'ouvre jamais l'interface de gestion ;
  - le service écrit la config sur l'entrée standard sans la fermer, donc sans EOF (`interactive.c`, `stdin_write` fermé seulement à la fin). OpenVPN attend indéfiniment la fin de la config ;
  - le script l'a arrêté par `Stop-Process`, que l'utilisateur a le droit de faire.
  - **Ce n'est pas une voie possible pour le paquet.**
- **Pilote** : l'utilisateur standard ouvre bien l'interface ovpn-dco par le service.

## Conclusions pour l'étape 2

1. **La config dynamique de l'app ne peut pas rester dans le dossier de l'app pour un utilisateur standard sans aide de l'installeur.** Il faut l'une de ces deux mises en œuvre, faite en administrateur par l'installeur :
   - **Piste A (recommandée)** :
     - créer « OpenVPN Administrators » s'il manque, et y ajouter l'utilisateur ;
     - effet **immédiat**, sans nouvelle session (cas 7) ;
     - la config reste dans `%LOCALAPPDATA%\…\openvpn_flutter` ;
     - portée limitée aux utilisateurs choisis ;
     - c'est ce que fait OpenVPN GUI.
   - **Piste B** :
     - un sous-dossier de `config_dir` ouvert en écriture (cas 4) ;
     - fonctionne, mais tout utilisateur pouvant y écrire peut faire lancer n'importe quelle config par le service ;
     - à réserver à une ACL limitée à l'utilisateur.
   - **Sans rien** : seuls les administrateurs, même non élevés (cas 8), peuvent se connecter.
2. **La ligne de commande prévue passe la liste blanche** : `--config`, `--management 127.0.0.1 <port> <fichier-mdp>`, `--management-hold`, `--management-query-passwords`, `--log` et `--verb`.
   - Le fichier de mot de passe de gestion peut être dans le dossier de l'app.
   - Les identifiants passent par l'interface de gestion (`username`/`password "Auth"`).
3. **Lecture de la réponse du service** : prendre la **ligne 2** comme message. Traduire `0x20000001` en `PlatformException` avec un code `openvpn_not_authorized` et ce message.
4. **Arrêt** : `signal SIGTERM` par l'interface de gestion, puis `TerminateProcess` en dernier recours, ce que le service permet à l'utilisateur. Ne pas compter sur la fermeture du tube.
5. **Ne pas utiliser `--config stdin`.**

## Correction du kit

`Test-InteractiveService.ps1` : `icacls` recevait `config_dir` avec son `\` final.

- Ce `\` échappait le guillemet de l'argument natif, d'où une erreur de syntaxe.
- Avec `$ErrorActionPreference = 'Stop'`, cette erreur **arrêtait le script** avant le test.
- Le chemin est désormais passé sans `\` final, et l'appel est protégé par `try`/`catch`.

## Non testé

La variante « `INTERACTIVE` membre du groupe » du README.
