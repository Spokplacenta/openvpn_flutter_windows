# Kit de test du risque n°1 : Interactive Service et utilisateur standard

Ce kit vérifie sur une machine réelle ce que l'analyse des sources prévoit (`ANALYSE.md`) : les emplacements de configuration et les options que l'Interactive Service d'OpenVPN 2.7 accepte d'un utilisateur **non administrateur**.

`Test-InteractiveService.ps1` :

1. affiche l'environnement : utilisateur, élévation, groupes, clés `HKLM\SOFTWARE\OpenVPN`, version, groupe « OpenVPN Administrators », service et droits de `config_dir` ;
2. écrit une config de test dans le dossier du cas ;
   - c'est une config cliente factice (`remote 192.0.2.1`, `auth-user-pass`, `peer-fingerprint` à zéro) qui passe les contrôles d'options d'OpenVPN sans clé réelle ;
3. ouvre `\\.\pipe\openvpn\service` et envoie le message de démarrage : répertoire de travail, options, entrée standard ;
   - les options sont `--config <fichier> --management 127.0.0.1 <port> [fichier-mdp] --management-hold --management-query-passwords --log %TEMP%\risk1-openvpn.log --verb 4` ;
4. affiche la réponse brute du service et son interprétation : `ACCEPTED` avec le PID, ou `REJECTED` avec le code et le message ;
5. en cas de succès :
   - se connecte à l'interface de gestion (`version`, `state`) ;
   - si `-ReleaseHold` est donné, libère l'attente et suit les `>STATE:` ;
   - lit un éventuel second message du service ;
   - **ferme le tube** et regarde si `openvpn.exe` survit ;
   - arrête `openvpn.exe` par `signal SIGTERM`, ou à défaut `Stop-Process` ;
6. affiche la fin du journal d'`openvpn.exe`.

Le script n'installe rien. Il n'écrit que la config de test, dans le dossier du cas, et dans `%TEMP%` : journal, et fichier de mot de passe effacé à la fin. Il ne demande aucune élévation.

## Préparation de la VM (Windows 11)

1. **En administrateur**, installer OpenVPN **2.7.x communautaire** (MSI officiel `OpenVPN-2.7.x-I00y-amd64.msi`, ou `arm64` selon le noyau), avec les composants par défaut. L'Interactive Service est inclus.
2. Créer un **utilisateur standard** (`Utilisateurs` seulement), par exemple `risk1`, et ouvrir une session avec lui.
3. Copier le dossier `tool/risk1/` sur la VM, par exemple dans `C:\risk1\`.
4. Dans une console PowerShell **non élevée** de cet utilisateur :

   ```powershell
   cd C:\risk1
   Set-ExecutionPolicy -Scope Process Bypass
   .\Test-InteractiveService.ps1 -Case AppDir
   ```

Pour copier la sortie : `.\Test-InteractiveService.ps1 -Case AppDir *>&1 | Tee-Object -FilePath "$env:TEMP\risk1-AppDir.txt"`.

## Cas à tester

Les cas 1 à 6 se font en **utilisateur standard, hors du groupe**. Le cas 7 refait 1 et 2 après l'ajout au groupe.

| # | Commande | Ce qui est testé | Attendu d'après les sources |
|---|---|---|---|
| 1 | `-Case AppDir` | dossier propre à l'app : `%LOCALAPPDATA%\OpenVpnFlutterWindowsRisk1` | **REJECTED** `0x20000001`, « You have specified a config file location … that requires admin approval … "OpenVPN Administrators" group » |
| 2 | `-Case UserConfig` | `%USERPROFILE%\OpenVPN\config` | **REJECTED** `0x20000001`, même message |
| 3 | `-Case GlobalDir` | `config_dir` global (`C:\Program Files\OpenVPN\config\`) | l'écriture échoue : le script donne la commande de copie à lancer en administrateur. Relancé ensuite : **ACCEPTED** avec PID, puis interface de gestion joignable et `>HOLD:` |
| 4 | `-Case GlobalSubdir -ManagementPasswordFile` | sous-dossier de `config_dir` ouvert en écriture par un « installeur » (le script donne les commandes `New-Item`/`icacls`), plus un fichier de mot de passe de gestion dans `%TEMP%` | **ACCEPTED**. L'interface de gestion demande `ENTER PASSWORD:` puis répond. |
| 5 | `-Case Stdin` | `--config stdin`, config dans le champ stdin | **REJECTED** `0x20000001` (`stdin` toujours refusé au non-autorisé) |
| 6 | `-Case DeniedOption` | option hors liste blanche (`--dev tun`), cas témoin | **REJECTED** `0x20000001`, « You have specified an option (--dev) that may be used only with admin approval … » |
| 7 | En administrateur : `net localgroup "OpenVPN Administrators" /add` puis `net localgroup "OpenVPN Administrators" risk1 /add`. Ensuite, **sans fermer la session** de `risk1`, refaire 1, 2 et 5. | rôle du groupe | **ACCEPTED** pour 1, 2 et 5, grâce à l'appartenance directe lue par `NetLocalGroupGetMembers`, effective sans nouvelle session |

### Variantes utiles

- Ajouter `-ReleaseHold` à un cas accepté (3, 4 ou 7). On doit voir :
  - `>STATE:…,RESOLVE` ou `WAIT` ;
  - `>PASSWORD:Need 'Auth'`, auquel le script répond avec des identifiants factices ;
  - des tentatives vers 192.0.2.1 sans réponse.
- En administrateur, ajouter `INTERACTIVE` au groupe au lieu de l'utilisateur : `net localgroup "OpenVPN Administrators" INTERACTIVE /add`.
  - Refaire 1 **avant**, puis **après** une nouvelle session de `risk1`.
  - Hypothèse : refusé avant, accepté après, car le SID du groupe n'entre dans le jeton qu'à l'ouverture de session.
- Ouvrir une session avec un **administrateur non élevé** et refaire 1. Attendu : **ACCEPTED**, car le service reconnaît le SID Administrators même en *deny-only*.
- Après les tests, en administrateur : retirer l'utilisateur ou le groupe, et supprimer le sous-dossier et la config copiés dans `config_dir`.

## Interpréter les résultats

- **`=> ACCEPTED, openvpn.exe PID n`** : le service a validé options et emplacement, puis lancé `openvpn.exe` sous le compte de l'utilisateur. L'interface de gestion doit alors être joignable.
  - Si elle ne l'est pas, lire le journal affiché à la fin : erreur d'option ou de fichier dans la config.
- **`=> REJECTED 0x20000001`** : refus de validation. Le **message utile est la deuxième ligne** de la réponse brute.
  - Elle commence par « You have specified a config file location » pour l'emplacement, ou par « You have specified an option » pour une option.
- **`=> REJECTED 0x20000000`**, en second message après un PID : `openvpn.exe` s'est arrêté avec une erreur, et le code de sortie suit. Voir le journal.
- **`=> ERROR 0x00000005`**, ou un autre code Win32 : échec système (accès refusé, service…). La deuxième ligne donne la fonction en cause.
- **« Cannot open \\.\pipe\openvpn\service »** : le service `OpenVPNServiceInteractive` n'est pas démarré.
- **« Closing the service pipe »** :
  - « still runs » confirme que fermer le tube n'arrête pas `openvpn.exe`. L'étape 2 devra arrêter par l'interface de gestion.
  - « is gone » contredit l'analyse : le noter.

## Résultats à rapporter

Pour chaque cas :

- la ligne `=>` ;
- les deux premières lignes de la réponse brute ;
- la sortie de la section « Environment » une seule fois, en particulier les droits de `config_dir` et l'état du groupe ;
- le résultat de « Closing the service pipe ».

Ces éléments décideront de la piste A, B ou C décrite dans `ANALYSE.md` § 4.
