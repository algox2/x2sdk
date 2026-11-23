// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: tssamp_rpc (custom) -- The samp_rpc page: a client that calls the account service, and every account it answers for
// Source: ts/samp_rpc/src/main.ts
//

// The page: a client of the account service, and its view.
//
// window.service holds the client, so the headless check can read what the
// page knows.
import { Service } from './service'
import { ServiceView } from './view'
import './style.css'

const service = new Service()
new ServiceView(document.getElementById('app'), service)
;(window as unknown as { service: Service }).service = service
service.start()
