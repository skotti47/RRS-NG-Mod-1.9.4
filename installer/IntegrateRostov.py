import pathlib as P, hashlib, re, sys
root=P.Path(__file__).parent
addon=root/'rostov-addon'; helper=addon/'RostovPatch.exe'
assert helper.is_file(),'RostovPatch.exe not ready'
sha=hashlib.sha256(helper.read_bytes()).hexdigest().upper()
for folder in [root/'v194'/'build-input',root/'v110'/'install-build']:
    original=folder/'ModSetup.iss'; bak=folder/'ModSetup.core.iss'
    if not bak.exists():bak.write_bytes(original.read_bytes())
    s=bak.read_text(encoding='utf-8-sig'); assert 'RostovHelperSHA' not in s
    s=s.replace('ShowLanguageDialog=no','ShowLanguageDialog=no\nInfoBeforeFile=ModInstallInfo_RU.txt',1)
    t='[Files]'; assert s.count(t)==1
    s=s.replace(t,'Name: "rostovturnouts"; Description: "Ростовский узел — разрешить установку визуальной анимации стрелок и изменение привязок моделей (с резервной копией)"; Flags: unchecked; GroupDescription: "Дополнительно: только для совпадающего маршрута. Топология, сигнализация и физика не изменяются."\n'+t,1)
    files=r'''Source: "..\..\rostov-addon\RostovPatch.exe"; DestDir: "{app}\rrs-ng-mod\install"; Flags: ignoreversion solidbreak
Source: "..\..\rostov-addon\payload\gate.tsv"; DestDir: "{app}\rrs-ng-mod\install\rostov-stage"; Flags: ignoreversion; Check: NeedRostov
Source: "..\..\rostov-addon\payload\objects.patch"; DestDir: "{app}\rrs-ng-mod\install\rostov-stage"; Flags: ignoreversion; Check: NeedRostov
Source: "..\..\rostov-addon\payload\map.patch"; DestDir: "{app}\rrs-ng-mod\install\rostov-stage"; Flags: ignoreversion; Check: NeedRostov
Source: "..\..\rostov-addon\payload\assets.tsv"; DestDir: "{app}\rrs-ng-mod\install\rostov-stage"; Flags: ignoreversion; Check: NeedRostov
Source: "..\..\rostov-addon\payload\ng_turnouts.json"; DestDir: "{app}\rrs-ng-mod\install\rostov-stage"; Flags: ignoreversion; Check: NeedRostov
Source: "..\..\rostov-addon\payload\ng_turnouts\*"; DestDir: "{app}\rrs-ng-mod\install\rostov-stage\ng_turnouts"; Flags: ignoreversion recursesubdirs createallsubdirs; Check: NeedRostov
'''
    s=s.replace('[Code]',files+'[Code]',1)
    s=s.replace('const\n  StockViewerSHA',f"const\n  RostovHelperSHA = '{sha}';\n  StockViewerSHA",1)
    s=s.replace('  ChecksDone: Boolean;','  ChecksDone: Boolean;\n  RostovVerified: Boolean;',1)
    q=r'''procedure PrepareRostov(R: String);
var Route, H, Args: String; E: Integer;
begin
  RostovVerified := False;
  if not WizardIsTaskSelected('rostovturnouts') then Exit;
  Route := R+'\routes\rostovskij_uzel';
  if not DirExists(Route) or not PathHasNoReparse(Route) then begin
    Log('Rostov option skipped: route missing or reparse path.');
    if not WizardSilent then MsgBox('Ростовский узел не найден в выбранной установке RRS. Основной мод будет установлен без дополнительной анимации Ростова.',mbInformation,MB_OK);
    Exit;
  end;
  try
    ExtractTemporaryFile('RostovPatch.exe');
    ExtractTemporaryFile('gate.tsv');
    ExtractTemporaryFile('objects.patch');
    ExtractTemporaryFile('map.patch');
    ExtractTemporaryFile('assets.tsv');
  except
    Log('Rostov option skipped: attachment extraction error.');
    if not WizardSilent then MsgBox('Не удалось подготовить проверку Ростовского узла. Основной мод будет установлен без его изменений.',mbError,MB_OK);
    Exit;
  end;
  H := ExpandConstant('{tmp}\RostovPatch.exe');
  if not VerifyFile(H,RostovHelperSHA) then Exit;
  Args := 'check "'+Route+'" "'+ExpandConstant('{tmp}')+'"';
  if not Exec(H,Args,R,SW_HIDE,ewWaitUntilTerminated,E) then E := 2;
  RostovVerified := E = 0;
  Log('Rostov option preflight: exit '+IntToStr(E));
  if not RostovVerified and not WizardSilent then MsgBox('Ростовский узел не совпал с проверенной исходной версией, либо уже содержит анимацию/доработки. Маршрут не будет изменён; основной мод установится штатно.',mbInformation,MB_OK);
end;

function NeedRostov: Boolean;
begin
  Result := RostovVerified;
end;

procedure ApplyRostov(R: String);
var Route, H, Stage, Backup, Args: String; E: Integer;
begin
  if not RostovVerified then Exit;
  Route := R+'\routes\rostovskij_uzel';
  H := R+'\rrs-ng-mod\install\RostovPatch.exe';
  Stage := R+'\rrs-ng-mod\install\rostov-stage';
  Backup := R+'\rrs-ng-mod\backup\rostov';
  if not VerifyFile(H,RostovHelperSHA) then E := 2
  else begin
    Args := 'apply "'+Route+'" "'+Stage+'" "'+Backup+'"';
    if not Exec(H,Args,R,SW_HIDE,ewWaitUntilTerminated,E) then E := 2;
  end;
  Log('Rostov option apply: exit '+IntToStr(E));
  if E = 0 then begin
    Log('Rostov animated turnouts installed; original map/ref backed up and unchanged topology verified.');
    Exit;
  end;
  if E = 3 then begin
    MsgBox('Критическая ошибка при изменении Ростовского узла. Не запускайте этот маршрут до восстановления; резервная копия сохранена в rrs-ng-mod\backup\rostov. Основной Viewer установлен.',mbError,MB_OK);
    Exit;
  end;
  if not WizardSilent then MsgBox('Установка дополнительных стрелок Ростова пропущена: маршрут не изменён или исходные файлы восстановлены. Основной мод установлен.',mbInformation,MB_OK);
end;

procedure RestoreRostov(R: String);
var Route, H, Stage, Backup, Args: String; E: Integer;
begin
  Backup := R+'\rrs-ng-mod\backup\rostov';
  if not DirExists(Backup) then Exit;
  Route := R+'\routes\rostovskij_uzel';
  H := R+'\rrs-ng-mod\install\RostovPatch.exe';
  Stage := R+'\rrs-ng-mod\install\rostov-stage';
  if not VerifyFile(H,RostovHelperSHA) then RaiseException('Не удалось проверить компонент восстановления Ростова; исходная копия сохранена.');
  Args := 'restore "'+Route+'" "'+Stage+'" "'+Backup+'"';
  if not Exec(H,Args,R,SW_HIDE,ewWaitUntilTerminated,E) then E := 2;
  Log('Rostov option restore: exit '+IntToStr(E));
  if E = 0 then Exit;
  if E = 1 then begin
    MsgBox('Ростовский узел изменён после установки мода. Его файлы и резервная копия сохранены, чтобы не потерять ваши доработки.',mbInformation,MB_OK);
    Exit;
  end;
  RaiseException('Не удалось безопасно восстановить файлы Ростовского узла. Удаление остановлено; резервная копия сохранена в rrs-ng-mod\backup\rostov.');
end;

'''
    a=s.index('function PrepareToInstall(');s=s[:a]+q+s[a:]
    needle='  ChecksDone := True;\n';assert needle in s;s=s.replace(needle,'  PrepareRostov(ExpandConstant(\'{app}\'));\n'+needle,1)
    marker="  Log('NG Mod active: stock launcher and simulator untouched; original Viewer saved and SHA verified.');";assert marker in s;s=s.replace(marker,marker+'\n  ApplyRostov(R);',1)
    marker="  S := RunningError(R,H);\n  if S <> '' then RaiseException(S);\n  if VerifyFile(V,ProxySHA)";assert marker in s;s=s.replace(marker,"  S := RunningError(R,H);\n  if S <> '' then RaiseException(S);\n  RestoreRostov(R);\n  if VerifyFile(V,ProxySHA)",1)
    original.write_text(s,encoding='utf-8-sig')
    (folder/'ModInstallInfo_RU.txt').write_text('''RRS NG Mod — независимое дополнение для штатного RRS

Мод не устанавливает наш лаунчер, сайт, TC или Hotkeys. Оригинальный Viewer сохраняется в резервной копии и восстанавливается при удалении. Запускайте обычный лаунчер RRS.

НЕОБЯЗАТЕЛЬНО: АНИМИРОВАННЫЕ СТРЕЛКИ РОСТОВСКОГО УЗЛА

На странице дополнительных задач есть отдельная галочка (по умолчанию выключена). Вы даёте разрешение на установку папки ng_turnouts и файла ng_turnouts.json и изменение двух файлов визуальных привязок: objects.ref и topology/map/route1.map. Это необходимо для анимации 932 визуальных частей (907 логических сторон). Топология, физика, управление стрелками, signals и сигнализация не изменяются, 16 неподготовленных сторон остаются штатными. Оригиналы двух файлов сохраняются в rrs-ng-mod/backup/rostov. Установка автоматически пропускается, если проверка версии маршрута, исходных моделей и траекторий не пройдена или уже установлены другие стрелки. При удалении исходные привязки восстанавливаются, только если они и добавленные модели не были изменены вами; иначе ваши файлы и резерв сохраняются. Маршрут Ростовский узел должен быть установлен отдельно. Авторы маршрута: Александр Мищенко; авторы моделей: Азер Рустамов, Георгий Кедря.

Остальные маршруты: анимация проверенных вариантов испытательного полигона добавляется отдельной задачей. Пользовательские маршруты не заменяются.''',encoding='utf-8-sig')
    print(folder,'updated helper',sha)
