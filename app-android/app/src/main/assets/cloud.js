// Conta Ecofy e estado do sensor, pela biblioteca oficial do Firebase (Cloud.java). Formato em
// sensor-porta/docs/firebase.md. O login fica guardado pela biblioteca; o app não guarda a senha.
"use strict";
const Cloud = (() => {
  let account = null;
  localStorage.removeItem("ecofy-conta"); // login das versões 0.11 a 0.13, que a biblioteca não aproveita
  return {
    account: () => account,
    async load() { account = await Native.call("cloudAccount"); },
    async signIn(email, password) { account = await Native.call("cloudEnter", {create: false, email, password}); },
    async signUp(email, password) { account = await Native.call("cloudEnter", {create: true, email, password}); },
    // devolve o e-mail quando falta a senha para juntar o Google à conta que já existe
    async google() {
      const r = await Native.call("cloudGoogle");
      if (r.link) return r.link;
      account = r;
      return "";
    },
    reset: email => Native.call("cloudReset", {email}),
    async signOut() { account = null; await Native.call("cloudSignOut"); },
    register: sensor => Native.call("cloudRegister", {sensor}),
    settings: (sensor, values) => Native.call("cloudSettings", {sensor, values}),
    latestFirmware: () => Native.call("firmwareLatest"),
    home: () => Native.call("cloudHome"), // {home, sensors: {id: estado ou null}}
    save: values => Native.call("cloudSave", {values}), // caminhos dentro de users/<uid>
    watch(sensor) { Native.call("cloudWatch", {sensor}).catch(() => {}); } // null = desconectar
  };
})();
