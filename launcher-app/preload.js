'use strict';
const { contextBridge, ipcRenderer, webUtils } = require('electron');
const names = ['state', 'original', 'answers', 'switchTo', 'open', 'page', 'news', 'link', 'look', 'install', 'pause', 'cancel', 'remove', 'updateLauncher', 'setting', 'shortcut', 'show', 'library', 'find',
  'mods', 'modPicture', 'modSize', 'modSwitch', 'modSet', 'modAdd', 'modRemove', 'modFolder', 'modFind', 'modGet', 'modStop'];
contextBridge.exposeInMainWorld('launcher', {
  ...Object.fromEntries(names.map((n) => [n, (value) => ipcRenderer.invoke(n, value)])),
  modDrop: (file) => ipcRenderer.invoke('modAdd', webUtils.getPathForFile(file)),
  changed: (fn) => { ipcRenderer.on('state', (e, state) => fn(state)); },
});
