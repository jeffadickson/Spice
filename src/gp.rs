//! Immutable wire parameters and full-node DC provider integration.
use crate::{
    error::{ErrorCode, SimError, SimResult},
    ids::NodeId,
};
use serde::{Deserialize, Serialize};
use std::{
    collections::BTreeMap,
    sync::{Arc, OnceLock},
};
fn cache() -> Arc<OnceLock<SimResult<spice_gp_host::Model>>> {
    Arc::new(OnceLock::new())
}
/// Exact upstream parameter units are preserved. Internal names define the full
/// local-node order; executable and logging paths are never part of wire data.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Model {
    polarity: i32,
    temperature_celsius: f64,
    gmin_siemens: f64,
    #[serde(deserialize_with = "unique_parameters")]
    model_parameters: BTreeMap<String, f64>,
    #[serde(deserialize_with = "unique_parameters")]
    instance_parameters: BTreeMap<String, f64>,
    internal_node_names: Vec<String>,
    #[serde(skip, default = "cache")]
    cached: Arc<OnceLock<SimResult<spice_gp_host::Model>>>,
}
impl Model {
    pub(crate) fn validate(&self) -> SimResult<()> {
        if !matches!(self.polarity, -1 | 1)
            || !self.temperature_celsius.is_finite()
            || self.temperature_celsius <= -273.15
            || !self.gmin_siemens.is_finite()
            || self.gmin_siemens < 0.
            || self.model_parameters.len() + self.instance_parameters.len() > 2048
            || self.internal_node_names.len() > 59
        {
            return Err(SimError::invalid(
                "invalid Gummel-Poon DC model configuration",
            ));
        }
        let mut names = std::collections::BTreeSet::new();
        if self
            .internal_node_names
            .iter()
            .any(|n| n.is_empty() || !n.is_ascii() || n.contains('\0') || !names.insert(n))
        {
            return Err(SimError::invalid("invalid GP internal-node metadata"));
        }
        for (name, value) in self
            .model_parameters
            .iter()
            .chain(&self.instance_parameters)
        {
            if name.is_empty()
                || !name.is_ascii()
                || name.contains('\0')
                || matches!(name.as_str(), "npn" | "pnp")
                || !value.is_finite()
            {
                return Err(SimError::invalid("invalid Gummel-Poon scalar parameter"));
            }
        }
        Ok(())
    }
    pub(crate) fn native(&self) -> SimResult<&spice_gp_host::Model> {
        self.cached
            .get_or_init(|| {
                self.validate()?;
                let parameters: Vec<_> = [
                    (spice_gp_host::Scope::Model, &self.model_parameters),
                    (spice_gp_host::Scope::Instance, &self.instance_parameters),
                ]
                .into_iter()
                .flat_map(|(scope, values)| {
                    values
                        .iter()
                        .map(move |(name, value)| spice_gp_host::Parameter {
                            scope,
                            name: name.clone(),
                            value: spice_gp_host::Value::CatalogNumber(*value),
                        })
                })
                .collect();
                let model = spice_gp_host::Model::new(
                    self.polarity,
                    &parameters,
                    self.temperature_celsius,
                    self.gmin_siemens,
                )
                .map_err(error)?;
                if model.nodes()[4..] != self.internal_node_names {
                    return Err(SimError::new(
                        ErrorCode::Unsupported,
                        "Gummel-Poon internal-node description mismatch",
                    ));
                }
                Ok(model)
            })
            .as_ref()
            .map_err(Clone::clone)
    }
    pub(crate) fn evaluate(
        &self,
        nodes: &[NodeId],
        state: &[f64],
    ) -> SimResult<spice_gp_host::Trial> {
        let bias: Vec<_> = nodes
            .iter()
            .map(|node| node.unknown().map_or(0., |i| state[i]))
            .collect();
        self.native()?.evaluate(&bias).map_err(error)
    }
    pub(crate) fn count(&self) -> usize {
        4 + self.internal_node_names.len()
    }
}
fn error(e: spice_gp_host::Error) -> SimError {
    let code = match &e {
        spice_gp_host::Error::InvalidInput(_) => ErrorCode::InvalidInput,
        spice_gp_host::Error::Unavailable(_) => ErrorCode::Unsupported,
        spice_gp_host::Error::Native { code: 4, .. } => ErrorCode::Unsupported,
        spice_gp_host::Error::Native {
            code: 1 | 2 | 3, ..
        } => ErrorCode::InvalidInput,
        spice_gp_host::Error::Native { code: 6, .. } => ErrorCode::IoError,
        spice_gp_host::Error::Native { .. } => ErrorCode::NumericalFailure,
    };
    SimError::new(code, e.to_string())
}

// Reject raw duplicate/case-colliding scalar keys before BTreeMap can erase evidence.
fn unique_parameters<'de, D: serde::Deserializer<'de>>(
    d: D,
) -> Result<BTreeMap<String, f64>, D::Error> {
    struct V;
    impl<'de> serde::de::Visitor<'de> for V {
        type Value = BTreeMap<String, f64>;
        fn expecting(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
            f.write_str("unique case-insensitive scalar parameter keys")
        }
        fn visit_map<A: serde::de::MapAccess<'de>>(
            self,
            mut a: A,
        ) -> Result<Self::Value, A::Error> {
            let mut out = BTreeMap::new();
            while let Some((key, value)) = a.next_entry::<String, f64>()? {
                let key = key.to_ascii_lowercase();
                if out.insert(key, value).is_some() {
                    return Err(serde::de::Error::custom("duplicate GP scalar parameter"));
                }
            }
            Ok(out)
        }
    }
    d.deserialize_map(V)
}
